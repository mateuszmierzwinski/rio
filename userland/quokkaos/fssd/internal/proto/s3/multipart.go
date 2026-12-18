package s3

import (
	"bytes"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"io"
	"sort"
	"sync"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Limits of the upload manifests.
const (
	manifestHeaderMax = 4096    // the binding line
	manifestMax       = 8 << 20 // every part record, re-uploads included
)

// uploads is the multipart registry.
//
// The choice: every upload is a manifest staged in its bucket's reserved
// area (Tree.Stage key "s3m-<id>") — a JSON binding line (bucket, key,
// owning user), then one JSON line appended per part uploaded — and each
// part's bytes are a staged file of their own ("s3p-<id>-<n>-<salt>"), so
// an upload survives a dropped connection and a restart, and two uploads
// of one part number never write the same file. Appending keeps a part
// O(1) however many came before. The in-memory index makes the common
// path cheap, bounds the uploads in progress (MaxUploads) and serves
// ListMultipartUploads; after a restart an upload is known again the
// first time its id is used (ListMultipartUploads shows only those).
// Abandoned uploads are not swept: they stay in the reserved area until
// aborted (a panel janitor's job).
//
// The id is 128 random bits in hex: unguessable, and validUploadID allows
// nothing else to become a staging key. Every use checks the binding, so
// another user's id (or another key's) is NoSuchUpload.
type uploads struct {
	mu    sync.Mutex // protects index, and serialises manifest appends
	index map[string]*uploadState
	max   int
	now   func() time.Time
}

// newUploadRegistry is an empty registry of at most maxUploads uploads.
func newUploadRegistry(maxUploads int, now func() time.Time) uploadRegistry {
	return &uploads{index: map[string]*uploadState{}, max: maxUploads, now: now}
}

func (u *uploads) create(tree fsys.Tree, meta uploadMeta) (string, error) {
	id := newUploadID()
	if err := u.reserve(id, meta); err != nil {
		return "", err
	}
	if err := writeManifestHeader(tree, id, meta); err != nil {
		u.drop(id)
		return "", err
	}
	return id, nil
}

// reserve indexes a new upload if there is room.
func (u *uploads) reserve(id string, meta uploadMeta) error {
	u.mu.Lock()
	defer u.mu.Unlock()
	if len(u.index) >= u.max {
		return errTooManyUploads
	}
	u.index[id] = &uploadState{meta: meta}
	return nil
}

func (u *uploads) drop(id string) {
	u.mu.Lock()
	defer u.mu.Unlock()
	delete(u.index, id)
}

func (u *uploads) meta(tree fsys.Tree, id string, want uploadMeta) (uploadMeta, error) {
	if !validUploadID(id) {
		return uploadMeta{}, errNoSuchUpload
	}
	if s, ok := u.lookup(id); ok {
		if s.claimed || !sameBinding(s.meta, want) {
			return uploadMeta{}, errNoSuchUpload
		}
		return s.meta, nil
	}
	m, err := readManifestHeader(tree, id)
	if err != nil || !sameBinding(m, want) {
		return uploadMeta{}, errNoSuchUpload
	}
	u.remember(id, m)
	return m, nil
}

// lookup is an indexed upload (a copy, so no lock is held by the caller).
func (u *uploads) lookup(id string) (uploadState, bool) {
	u.mu.Lock()
	defer u.mu.Unlock()
	s, ok := u.index[id]
	if !ok {
		return uploadState{}, false
	}
	return *s, true
}

// remember indexes an upload found on disk after a restart.
func (u *uploads) remember(id string, m uploadMeta) {
	u.mu.Lock()
	defer u.mu.Unlock()
	if _, ok := u.index[id]; !ok {
		u.index[id] = &uploadState{meta: m}
	}
}

func (u *uploads) addPart(tree fsys.Tree, id string, rec partRecord) error {
	line, err := json.Marshal(rec)
	if err != nil {
		return errInternal
	}
	u.mu.Lock()
	defer u.mu.Unlock()
	if s, ok := u.index[id]; !ok || s.claimed {
		return errNoSuchUpload
	}
	st, err := tree.Stage(manifestKey(id))
	if err != nil {
		return err
	}
	defer closeQuietly(st)
	size, err := st.Size()
	if err != nil || size == 0 || size > manifestMax {
		return errNoSuchUpload
	}
	_, err = st.WriteAt(append(line, '\n'), size)
	return err
}

func (u *uploads) parts(tree fsys.Tree, id string) (map[int]partRecord, error) {
	m, err := readManifest(tree, id)
	return m.latest, err
}

func (u *uploads) claim(id string) error {
	u.mu.Lock()
	defer u.mu.Unlock()
	s, ok := u.index[id]
	if !ok || s.claimed {
		return errNoSuchUpload
	}
	s.claimed = true
	return nil
}

func (u *uploads) release(id string) {
	u.mu.Lock()
	defer u.mu.Unlock()
	if s, ok := u.index[id]; ok {
		s.claimed = false
	}
}

func (u *uploads) finish(tree fsys.Tree, id string) error {
	defer u.drop(id)
	m, err := readManifest(tree, id)
	for _, key := range m.stages {
		discardStage(tree, key)
	}
	discardStage(tree, manifestKey(id))
	return err
}

func (u *uploads) list(bucket, owner string) []uploadListing {
	u.mu.Lock()
	defer u.mu.Unlock()
	out := make([]uploadListing, 0)
	for id, s := range u.index {
		if s.meta.Bucket == bucket && s.meta.Owner == owner && !s.claimed {
			out = append(out, uploadListing{ID: id, Meta: s.meta})
		}
	}
	sort.Slice(out, func(i, j int) bool {
		return out[i].Meta.Key < out[j].Meta.Key || (out[i].Meta.Key == out[j].Meta.Key && out[i].ID < out[j].ID)
	})
	return out
}

// writeManifestHeader starts an upload's manifest with its binding.
func writeManifestHeader(tree fsys.Tree, id string, meta uploadMeta) error {
	line, err := json.Marshal(meta)
	if err != nil {
		return errInternal
	}
	st, err := tree.Stage(manifestKey(id))
	if err != nil {
		return err
	}
	defer closeQuietly(st)
	if err := st.Truncate(0); err != nil {
		return err
	}
	_, err = st.WriteAt(append(line, '\n'), 0)
	return err
}

// readStaged reads a whole staged file of at most limit bytes. A missing
// one (Stage made it empty just now) is discarded again and NoSuchUpload.
func readStaged(tree fsys.Tree, key string, limit int64) ([]byte, error) {
	st, err := tree.Stage(key)
	if err != nil {
		return nil, errNoSuchUpload
	}
	size, err := st.Size()
	if err != nil || size == 0 {
		_ = st.Discard()
		return nil, errNoSuchUpload
	}
	defer closeQuietly(st)
	buf := make([]byte, min(size, limit))
	n, err := st.ReadAt(buf, 0)
	if err != nil && err != io.EOF {
		return nil, errInternal
	}
	return buf[:n], nil
}

// readManifestHeader is an upload's binding line.
func readManifestHeader(tree fsys.Tree, id string) (uploadMeta, error) {
	buf, err := readStaged(tree, manifestKey(id), manifestHeaderMax)
	if err != nil {
		return uploadMeta{}, err
	}
	line, _, _ := bytes.Cut(buf, []byte("\n"))
	var m uploadMeta
	if json.Unmarshal(line, &m) != nil {
		return uploadMeta{}, errNoSuchUpload
	}
	return m, nil
}

// readManifest is an upload's part records.
func readManifest(tree fsys.Tree, id string) (manifest, error) {
	buf, err := readStaged(tree, manifestKey(id), manifestMax)
	if err != nil {
		return manifest{latest: map[int]partRecord{}}, err
	}
	return parseManifestParts(id, buf), nil
}

// discardStage deletes a staged file by key, if it is there.
func discardStage(tree fsys.Tree, key string) {
	if st, err := tree.Stage(key); err == nil {
		_ = st.Discard()
	}
}

// newUploadID is 128 random bits in hex.
func newUploadID() string {
	var b [uploadIDHexLength / 2]byte
	_, _ = rand.Read(b[:])
	return hex.EncodeToString(b[:])
}

// newPartSalt is 32 random bits in hex.
func newPartSalt() string {
	var b [4]byte
	_, _ = rand.Read(b[:])
	return hex.EncodeToString(b[:])
}

// partsReader reads the chosen parts back to back, opening one staged file
// at a time (10,000 parts must not mean 10,000 open files).
type partsReader struct {
	tree  fsys.Tree
	parts []selectedPart
	cur   fsys.Staged
	sec   *io.SectionReader
}

func (p *partsReader) Read(b []byte) (int, error) {
	for {
		if p.sec == nil {
			if len(p.parts) == 0 {
				return 0, io.EOF
			}
			if err := p.openNext(); err != nil {
				return 0, err
			}
		}
		n, err := p.sec.Read(b)
		if err == io.EOF {
			p.closeCurrent()
			err = nil
		}
		if n > 0 || err != nil {
			return n, err
		}
	}
}

// openNext opens the next part's staged file.
func (p *partsReader) openNext() error {
	rec := p.parts[0].record
	p.parts = p.parts[1:]
	st, err := p.tree.Stage(rec.Stage)
	if err != nil {
		return errInvalidPart
	}
	p.cur, p.sec = st, io.NewSectionReader(st, 0, rec.Size)
	return nil
}

// closeCurrent closes the part being read (its file stays staged).
func (p *partsReader) closeCurrent() {
	if p.cur != nil {
		_ = p.cur.Close()
	}
	p.cur, p.sec = nil, nil
}
