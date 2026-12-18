package uploads

import (
	"context"
	"crypto/rand"
	"encoding/base64"
	"io"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// maxUploadSize bounds one upload (16 TiB): it keeps the chunk bitset of
// one record small however large a size a client claims.
const maxUploadSize = 1 << 44

// idBytes is an upload id's entropy (128 bits, 22 characters): ids are
// unguessable, so one user cannot probe another's uploads.
const idBytes = 16

// service is Service over the Directory and a journal.
type service struct {
	mu      sync.Mutex // protects records and serialises journal writes
	dir     shares.Directory
	journal Journal
	clock   Clock
	policy  Policy
	records map[string]*Record
}

// New is the uploads service, resuming the journalled uploads.
func New(dir shares.Directory, journal Journal, clock Clock, policy Policy) (Service, error) {
	recs, err := journal.Load()
	if err != nil {
		return nil, ErrJournal
	}
	s := &service{dir: dir, journal: journal, clock: clock, policy: policy, records: map[string]*Record{}}
	for i := range recs {
		r := recs[i]
		if fsys.ValidStageKey(r.ID) && r.ChunkSize > 0 && int64(len(r.Received)) == (ChunkCount(r.Size, r.ChunkSize)+63)/64 {
			s.records[r.ID] = &r
		}
	}
	return s, nil
}

// writable is the caller's Tree of share over HTTP, refusing read-only.
func (s *service) writable(ctx context.Context, who auth.Principal, share string) (fsys.Tree, error) {
	t, err := s.dir.Open(ctx, who, shares.HTTP, share)
	if err != nil {
		return nil, err
	}
	if !fsys.CanWrite(t.Perm()) {
		return nil, fsys.ErrReadOnly
	}
	return t, nil
}

func (s *service) Begin(ctx context.Context, who auth.Principal, share, path string, size int64) (Status, error) {
	if size < 0 || size > maxUploadSize {
		return Status{}, ErrBadSize
	}
	t, err := s.writable(ctx, who, share)
	if err != nil {
		return Status{}, err
	}
	clean, err := checkTarget(t, path, size)
	if err != nil {
		return Status{}, err
	}
	id, err := newID()
	if err != nil {
		return Status{}, err
	}
	rec := &Record{ID: id, User: who.User, Share: share, Path: clean, Size: size, ChunkSize: s.policy.ChunkSize,
		Received: NewBitset(ChunkCount(size, s.policy.ChunkSize)), Created: s.clock.Now().UTC()}
	if err := s.add(rec); err != nil {
		return Status{}, err
	}
	return s.statusOf(rec), nil
}

// checkTarget is the cleaned path an upload will be committed as: a file
// name whose directory exists, not a directory itself, and small enough
// for the volume's free space.
func checkTarget(t fsys.Tree, path string, size int64) (string, error) {
	clean, err := fsys.Clean(path)
	if err != nil || clean == "" {
		return "", ErrBadPath
	}
	if parent, err := t.Stat(fsys.Parent(clean)); err != nil || !parent.Dir {
		return "", ErrBadPath
	}
	if info, err := t.Stat(clean); err == nil && info.Dir {
		return "", ErrBadPath
	}
	// A filesystem that cannot report its free space (minikern answers
	// statfs for XFS only) does not refuse the upload: a full disk still
	// answers ErrNoSpace when it is written.
	if free, _, err := t.Usage(); err == nil && size > free {
		return "", ErrNoSpace
	}
	return clean, nil
}

// newID is a random upload id that is also a valid stage key.
func newID() (string, error) {
	raw := make([]byte, idBytes)
	if _, err := rand.Read(raw); err != nil {
		return "", ErrRandom
	}
	return base64.RawURLEncoding.EncodeToString(raw), nil
}

// add records a new upload within the limits and journals it.
func (s *service) add(rec *Record) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if len(s.records) >= s.policy.MaxTotal || s.countFor(rec.User) >= s.policy.MaxPerUser {
		return ErrTooMany
	}
	s.records[rec.ID] = rec
	if err := s.save(); err != nil {
		delete(s.records, rec.ID)
		return err
	}
	return nil
}

// countFor is how many uploads user has in progress; the caller holds mu.
func (s *service) countFor(user string) int {
	n := 0
	for _, r := range s.records {
		if r.User == user {
			n++
		}
	}
	return n
}

// save journals every record; the caller holds mu.
func (s *service) save() error {
	out := make([]Record, 0, len(s.records))
	for _, r := range s.records {
		c := *r
		c.Received = append([]uint64(nil), r.Received...)
		out = append(out, c)
	}
	if err := s.journal.Save(out); err != nil {
		return ErrJournal
	}
	return nil
}

// owned is a copy of upload id when who began it; anyone else (and an
// unknown id) gets ErrNotFound.
func (s *service) owned(who auth.Principal, id string) (Record, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	r, ok := s.records[id]
	if !ok || r.User != who.User || who.User == "" {
		return Record{}, ErrNotFound
	}
	c := *r
	c.Received = append([]uint64(nil), r.Received...)
	return c, nil
}

func (s *service) Put(ctx context.Context, who auth.Principal, id string, start, end, total int64, body io.Reader) (Status, error) {
	rec, err := s.owned(who, id)
	if err != nil {
		return Status{}, err
	}
	idx := ChunkIndex(start, end, rec.Size, rec.ChunkSize)
	if total != rec.Size || idx < 0 {
		return Status{}, ErrBadRange
	}
	t, err := s.writable(ctx, who, rec.Share)
	if err != nil {
		return Status{}, err
	}
	if err := writeChunk(t, id, start, end-start+1, body); err != nil {
		return Status{}, err
	}
	return s.mark(id, idx)
}

// writeChunk writes exactly n bytes of body at off in the staged file. A
// failure to close the staged file after writing fails the chunk too, so a
// chunk is never marked as arrived when its bytes may not have landed.
func writeChunk(t fsys.Tree, id string, off, n int64, body io.Reader) (err error) {
	st, err := t.Stage(id)
	if err != nil {
		return err
	}
	defer func() {
		if cerr := st.Close(); cerr != nil && err == nil {
			err = cerr
		}
	}()
	got, err := io.Copy(io.NewOffsetWriter(st, off), io.LimitReader(body, n+1))
	if err != nil {
		return ErrShortChunk
	}
	if got != n {
		return ErrShortChunk
	}
	return nil
}

// mark records chunk idx of upload id as arrived and journals it.
func (s *service) mark(id string, idx int64) (Status, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	r, ok := s.records[id]
	if !ok {
		return Status{}, ErrNotFound
	}
	SetBit(r.Received, idx)
	if err := s.save(); err != nil {
		return Status{}, err
	}
	return s.statusOf(r), nil
}

func (s *service) Status(who auth.Principal, id string) (Status, error) {
	rec, err := s.owned(who, id)
	if err != nil {
		return Status{}, err
	}
	return s.statusOf(&rec), nil
}

// statusOf is a record as the uploader sees it.
func (s *service) statusOf(r *Record) Status {
	ranges, got := ReceivedRanges(r.Received, r.Size, r.ChunkSize)
	return Status{
		ID: r.ID, Share: r.Share, Path: r.Path, Size: r.Size, ChunkSize: r.ChunkSize,
		Received: got, Ranges: ranges, Complete: got == r.Size, Expires: r.Created.Add(s.policy.Expiry),
	}
}
