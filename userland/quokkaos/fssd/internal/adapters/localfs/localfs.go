// Package localfs is fsys.Tree over a directory of the machine's own
// filesystem: the one place a share's name becomes a path on the disk.
//
// Confinement is by construction rather than by resolution. Every name
// passes fsys.Clean (no "..", no NUL, no reserved area), and then every
// component of the path is Lstat'ed on the way down: a symbolic link is
// never followed, whether it points inside the share or out of it. None of
// the protocols can create a link, so a link in a share was put there by
// somebody with a shell — and serving it would let that somebody publish
// /etc through a share of /srv. os.Root would do this through openat, but
// minikern's syscalls are path-based, and this works on both.
package localfs

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// Directory and file modes for what fssd creates.
const (
	dirMode  = 0o755
	fileMode = 0o644
)

// Reserved-area subdirectories: temporary files for Create, staged uploads.
const (
	tmpDir   = "tmp"
	stageDir = "stage"
)

// tree is one share rooted at an absolute directory.
type tree struct {
	root string
	perm fsys.Perm
}

// New is the share rooted at dir (which must exist and be a directory, not
// a link) with the given permission.
func New(dir string, perm fsys.Perm) (fsys.Tree, error) {
	abs, err := filepath.Abs(dir)
	if err != nil {
		return nil, fsys.ErrInvalidName
	}
	st, err := os.Lstat(abs)
	if err != nil || !st.IsDir() {
		return nil, fsys.ErrNotFound
	}
	return &tree{root: abs, perm: perm}, nil
}

func (t *tree) Perm() fsys.Perm { return t.perm }

// path cleans a name and checks every existing component on the way down
// is a real directory (or, last, anything but a link). It returns the
// cleaned name and the absolute path; a missing tail is not an error here.
func (t *tree) path(name string) (string, string, error) {
	clean, err := fsys.Clean(name)
	if err != nil {
		return "", "", err
	}
	if err := t.checkNoLinks(clean); err != nil {
		return "", "", err
	}
	return clean, t.abs(clean), nil
}

func (t *tree) abs(clean string) string {
	if clean == "" {
		return t.root
	}
	return t.root + "/" + clean
}

// checkNoLinks Lstat's each existing prefix of clean. A link anywhere is
// ErrNotFound (as if it were not there); a file in the middle is ErrNotDir.
func (t *tree) checkNoLinks(clean string) error {
	at := t.root
	parts := splitClean(clean)
	for i, c := range parts {
		at += "/" + c
		st, err := os.Lstat(at)
		if errors.Is(err, fs.ErrNotExist) {
			return nil
		}
		if err != nil {
			return mapErr(err)
		}
		if st.Mode()&fs.ModeSymlink != 0 {
			return fsys.ErrNotFound
		}
		if i < len(parts)-1 && !st.IsDir() {
			return fsys.ErrNotDir
		}
	}
	return nil
}

func (t *tree) writable() error {
	if !fsys.CanWrite(t.perm) {
		return fsys.ErrReadOnly
	}
	return nil
}

func (t *tree) Stat(name string) (fsys.Info, error) {
	clean, p, err := t.path(name)
	if err != nil {
		return fsys.Info{}, err
	}
	st, err := os.Lstat(p)
	if err != nil {
		return fsys.Info{}, mapErr(err)
	}
	return infoOf(fsys.Base(clean), st), nil
}

func (t *tree) List(name string) ([]fsys.Info, error) {
	_, p, err := t.path(name)
	if err != nil {
		return nil, err
	}
	entries, err := os.ReadDir(p)
	if err != nil {
		return nil, mapErr(err)
	}
	out := make([]fsys.Info, 0, len(entries))
	for _, e := range entries {
		if info, ok := listable(p, e); ok {
			out = append(out, info)
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name < out[j].Name })
	return out, nil
}

// listable is a directory entry as a listing shows it: links, devices and
// the reserved area are left out.
func listable(dir string, e fs.DirEntry) (fsys.Info, bool) {
	if _, err := fsys.Clean(e.Name()); err != nil {
		return fsys.Info{}, false
	}
	st, err := os.Lstat(dir + "/" + e.Name())
	if err != nil || (!st.Mode().IsRegular() && !st.IsDir()) {
		return fsys.Info{}, false
	}
	return infoOf(e.Name(), st), true
}

func (t *tree) Open(name string) (fsys.ReadFile, error) {
	clean, p, err := t.path(name)
	if err != nil {
		return nil, err
	}
	st, err := os.Lstat(p)
	if err != nil {
		return nil, mapErr(err)
	}
	if st.IsDir() {
		return nil, fsys.ErrIsDir
	}
	if !st.Mode().IsRegular() {
		return nil, fsys.ErrNotFound
	}
	f, err := os.OpenFile(p, os.O_RDONLY|syscall.O_NOFOLLOW, 0) // #nosec G304 -- a share-root path built from fsys.Clean names, opened O_NOFOLLOW
	if err != nil {
		return nil, mapErr(err)
	}
	return &readFile{File: f, name: fsys.Base(clean)}, nil
}

func (t *tree) Create(name string) (fsys.WriteFile, error) {
	if err := t.writable(); err != nil {
		return nil, err
	}
	clean, p, err := t.target(name)
	if err != nil {
		return nil, err
	}
	tmp, err := t.reserved(tmpDir, randomName())
	if err != nil {
		return nil, err
	}
	f, err := os.OpenFile(tmp, os.O_WRONLY|os.O_CREATE|os.O_EXCL|syscall.O_NOFOLLOW, fileMode) // #nosec G304 G302 -- a share-root path built from fsys.Clean names, opened O_NOFOLLOW; share files are the drive owner's ordinary data (0644/0755); access is fssd's per-share ACL
	if err != nil {
		return nil, mapErr(err)
	}
	return &createFile{f: f, tmp: tmp, dst: p, clean: clean, t: t}, nil
}

// target is a name something will be written as: not the share itself, its
// parent an existing directory, and not an existing directory.
func (t *tree) target(name string) (string, string, error) {
	clean, p, err := t.path(name)
	if err != nil {
		return "", "", err
	}
	if clean == "" {
		return "", "", fsys.ErrIsDir
	}
	if err := t.parentIsDir(clean); err != nil {
		return "", "", err
	}
	if st, err := os.Lstat(p); err == nil && !st.Mode().IsRegular() {
		return "", "", fsys.ErrIsDir
	}
	return clean, p, nil
}

func (t *tree) parentIsDir(clean string) error {
	st, err := os.Lstat(t.abs(fsys.Parent(clean)))
	if err != nil {
		return mapErr(err)
	}
	if !st.IsDir() {
		return fsys.ErrNotDir
	}
	return nil
}

func (t *tree) Append(name string, offset int64) (fsys.WriteFile, error) {
	if err := t.writable(); err != nil {
		return nil, err
	}
	_, p, err := t.target(name)
	if err != nil {
		return nil, err
	}
	f, err := openAt(p, offset)
	if err != nil {
		return nil, err
	}
	return &appendFile{f: f}, nil
}

// openAt opens p for writing at offset: offset 0 may create it, any other
// must be within it; what lies past offset is cut off.
func openAt(p string, offset int64) (*os.File, error) {
	flags := os.O_WRONLY | syscall.O_NOFOLLOW
	if offset == 0 {
		flags |= os.O_CREATE
	}
	f, err := os.OpenFile(p, flags, fileMode) // #nosec G304 G302 -- a share-root path built from fsys.Clean names, opened O_NOFOLLOW; share files are the drive owner's ordinary data (0644/0755); access is fssd's per-share ACL
	if err != nil {
		return nil, mapErr(err)
	}
	st, err := f.Stat()
	if err == nil && (offset < 0 || offset > st.Size()) {
		err = fsys.ErrBadOffset
	}
	if err == nil {
		err = f.Truncate(offset)
	}
	if err == nil {
		_, err = f.Seek(offset, 0)
	}
	if err != nil {
		_ = f.Close()
		return nil, mapErr(err)
	}
	return f, nil
}

func (t *tree) Mkdir(name string) error {
	if err := t.writable(); err != nil {
		return err
	}
	clean, p, err := t.path(name)
	if err != nil {
		return err
	}
	if clean == "" {
		return fsys.ErrExists
	}
	if err := t.parentIsDir(clean); err != nil {
		return err
	}
	return mapErr(os.Mkdir(p, dirMode)) // #nosec G301 -- share files are the drive owner's ordinary data (0644/0755); access is fssd's per-share ACL
}

func (t *tree) MkdirAll(name string) error {
	if err := t.writable(); err != nil {
		return err
	}
	clean, _, err := t.path(name)
	if err != nil {
		return err
	}
	at := ""
	for _, c := range splitClean(clean) {
		at = fsys.Join(at, c)
		if err := t.mkdirIfMissing(at); err != nil {
			return err
		}
	}
	return nil
}

func (t *tree) mkdirIfMissing(clean string) error {
	st, err := os.Lstat(t.abs(clean))
	if err == nil {
		if !st.IsDir() {
			return fsys.ErrNotDir
		}
		return nil
	}
	return mapErr(os.Mkdir(t.abs(clean), dirMode)) // #nosec G301 -- share files are the drive owner's ordinary data (0644/0755); access is fssd's per-share ACL
}

func (t *tree) Remove(name string) error {
	if err := t.writable(); err != nil {
		return err
	}
	clean, p, err := t.path(name)
	if err != nil {
		return err
	}
	if clean == "" {
		return fsys.ErrInvalidName
	}
	if _, err := os.Lstat(p); err != nil {
		return mapErr(err)
	}
	return mapErr(os.Remove(p))
}

func (t *tree) RemoveAll(name string) error {
	if err := t.writable(); err != nil {
		return err
	}
	clean, p, err := t.path(name)
	if err != nil {
		return err
	}
	if clean == "" {
		return fsys.ErrInvalidName
	}
	if _, err := os.Lstat(p); err != nil {
		return mapErr(err)
	}
	return mapErr(os.RemoveAll(p))
}

func (t *tree) Rename(from, to string) error {
	if err := t.writable(); err != nil {
		return err
	}
	fc, fp, err := t.path(from)
	if err != nil {
		return err
	}
	tc, tp, err := t.path(to)
	if err != nil {
		return err
	}
	if fc == "" || tc == "" || isInside(tc, fc) {
		return fsys.ErrInvalidName
	}
	return t.renameChecked(fp, tc, tp)
}

// renameChecked moves fp to tp after the checks Rename's contract makes: the
// source exists, the destination's parent is a directory, and a directory
// replaces nothing while a file replaces only a file.
func (t *tree) renameChecked(fp, tc, tp string) error {
	src, err := os.Lstat(fp)
	if err != nil {
		return mapErr(err)
	}
	if err := t.parentIsDir(tc); err != nil {
		return err
	}
	if dst, err := os.Lstat(tp); err == nil && (src.IsDir() || dst.IsDir()) {
		return fsys.ErrExists
	}
	return mapErr(os.Rename(fp, tp))
}

// isInside reports whether clean name a is b or lies beneath it.
func isInside(a, b string) bool {
	return a == b || len(a) > len(b) && a[:len(b)] == b && a[len(b)] == '/'
}

func (t *tree) Stage(key string) (fsys.Staged, error) {
	if err := t.writable(); err != nil {
		return nil, err
	}
	if !fsys.ValidStageKey(key) {
		return nil, fsys.ErrInvalidName
	}
	p, err := t.reserved(stageDir, key)
	if err != nil {
		return nil, err
	}
	f, err := os.OpenFile(p, os.O_RDWR|os.O_CREATE|syscall.O_NOFOLLOW, fileMode) // #nosec G304 G302 -- a share-root path built from fsys.Clean names, opened O_NOFOLLOW; share files are the drive owner's ordinary data (0644/0755); access is fssd's per-share ACL
	if err != nil {
		return nil, mapErr(err)
	}
	return &staged{f: f, path: p, t: t}, nil
}

// reserved is the path of leaf in a subdirectory of the share's reserved
// area, made on first use.
func (t *tree) reserved(sub, leaf string) (string, error) {
	dir := t.root + "/" + fsys.ReservedName + "/" + sub
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return "", mapErr(err)
	}
	return dir + "/" + leaf, nil
}

func (t *tree) Usage() (int64, int64, error) {
	var st syscall.Statfs_t
	if err := syscall.Statfs(t.root, &st); err != nil {
		return 0, 0, fsys.ErrIO
	}
	bs := int64(st.Bsize)                                    //nolint:unconvert // Bsize's type differs between architectures
	return int64(st.Bavail) * bs, int64(st.Blocks) * bs, nil // #nosec G115 -- statfs counts of a real filesystem (XFS max 8 EiB) fit int64
}

// randomName is a temporary file's name nobody can predict.
func randomName() string {
	var b [12]byte
	_, _ = rand.Read(b[:])
	return hex.EncodeToString(b[:])
}
