package service

import (
	"errors"
	"io/fs"
	"math"
	"syscall"
	"testing"
	"time"

	pb "mattmierzwinski.com/rio/tools/netfs/proto/netfspb"
)

// fakeStore records the last call and returns canned answers.
type fakeStore struct {
	entries []fs.DirEntry
	err     error
	wrote   int
	called  string
	mode    fs.FileMode
}

type fakeInfo struct{ dir bool }

func (f fakeInfo) Name() string { return "f" }
func (f fakeInfo) Size() int64  { return 3 }
func (f fakeInfo) Mode() fs.FileMode {
	if f.dir {
		return fs.ModeDir | 0o755
	}
	return 0o644
}
func (f fakeInfo) ModTime() time.Time { return time.Unix(7, 0) }
func (f fakeInfo) IsDir() bool        { return f.dir }
func (f fakeInfo) Sys() any           { return nil }

type fakeEntry struct{ name string }

func (e fakeEntry) Name() string               { return e.name }
func (e fakeEntry) IsDir() bool                { return false }
func (e fakeEntry) Type() fs.FileMode          { return 0 }
func (e fakeEntry) Info() (fs.FileInfo, error) { return fakeInfo{}, nil }

func (s *fakeStore) Stat(string) (fs.FileInfo, error) { s.called = "stat"; return fakeInfo{}, s.err }
func (s *fakeStore) ReadAt(_ string, _ int64, n int) ([]byte, error) {
	s.called = "read"
	return make([]byte, min(n, 3)), s.err
}
func (s *fakeStore) List(string) ([]fs.DirEntry, error) { s.called = "list"; return s.entries, s.err }
func (s *fakeStore) WriteAt(_ string, _ int64, d []byte) (int, error) {
	s.called = "write"
	s.wrote = len(d)
	return len(d), s.err
}
func (s *fakeStore) MkdirAll(string) error        { s.called = "mkdir"; return s.err }
func (s *fakeStore) Remove(string) error          { s.called = "unlink"; return s.err }
func (s *fakeStore) Truncate(string, int64) error { s.called = "truncate"; return s.err }
func (s *fakeStore) Rename(string, string) error  { s.called = "rename"; return s.err }
func (s *fakeStore) Chmod(_ string, m fs.FileMode) error {
	s.called = "chmod"
	s.mode = m
	return s.err
}
func (s *fakeStore) Readlink(string) (string, error) {
	s.called = "readlink"
	return "../../init.d/qmcd.toml", s.err
}

func TestReadlinkReturnsTheTarget(t *testing.T) {
	r := New(&fakeStore{}, Policy{ReadOnly: true}).Answer(&pb.Request{Op: pb.Op_OP_READLINK, Path: "/l"})
	if string(r.GetData()) != "../../init.d/qmcd.toml" || r.GetStatus() != 22 {
		t.Fatalf("readlink: %q status %d", r.GetData(), r.GetStatus())
	}
}

func TestReadOnlyRefusesEveryMutation(t *testing.T) {
	st := &fakeStore{}
	svc := New(st, Policy{ReadOnly: true})
	for op := range mutating {
		if got := svc.Answer(&pb.Request{Op: op, Path: "/x"}).GetStatus(); got != -int32(syscall.EROFS) {
			t.Errorf("%v: status %d, want EROFS", op, got)
		}
	}
	if st.called != "" {
		t.Fatalf("store reached: %s", st.called)
	}
	if got := svc.Answer(&pb.Request{Op: pb.Op_OP_STAT, Path: "/x"}); got.GetStatus() != 0 {
		t.Fatalf("stat refused under read-only: %d", got.GetStatus())
	}
}

func TestOffsetsPastInt64AreRefused(t *testing.T) {
	svc := New(&fakeStore{}, DefaultPolicy())
	for _, op := range []pb.Op{pb.Op_OP_READ, pb.Op_OP_WRITE, pb.Op_OP_TRUNCATE} {
		r := svc.Answer(&pb.Request{Op: op, Path: "/x", Offset: math.MaxUint64})
		if r.GetStatus() != -int32(syscall.EINVAL) {
			t.Errorf("%v: status %d, want EINVAL", op, r.GetStatus())
		}
	}
}

func TestWritesAreBoundedBySizeAndPolicy(t *testing.T) {
	svc := New(&fakeStore{}, Policy{MaxFile: 100})
	if r := svc.Answer(&pb.Request{Op: pb.Op_OP_WRITE, Data: make([]byte, MaxIO+1)}); r.GetStatus() != -int32(syscall.EINVAL) {
		t.Errorf("oversized write: %d", r.GetStatus())
	}
	if r := svc.Answer(&pb.Request{Op: pb.Op_OP_WRITE, Offset: 99, Data: []byte("ab")}); r.GetStatus() != -int32(syscall.EFBIG) {
		t.Errorf("write past MaxFile: %d", r.GetStatus())
	}
	if r := svc.Answer(&pb.Request{Op: pb.Op_OP_TRUNCATE, Offset: 101}); r.GetStatus() != -int32(syscall.EFBIG) {
		t.Errorf("truncate past MaxFile: %d", r.GetStatus())
	}
	if r := svc.Answer(&pb.Request{Op: pb.Op_OP_WRITE, Offset: 98, Data: []byte("ab")}); r.GetStatus() != 2 {
		t.Errorf("write within MaxFile: %d", r.GetStatus())
	}
}

func TestListIsCappedByEntriesAndBytes(t *testing.T) {
	st := &fakeStore{entries: []fs.DirEntry{fakeEntry{"a"}, fakeEntry{"bb"}, fakeEntry{"ccc"}}}
	if r := New(st, Policy{MaxEntries: 2}).Answer(&pb.Request{Op: pb.Op_OP_LIST}); r.GetStatus() != -int32(syscall.E2BIG) {
		t.Errorf("over MaxEntries: %d", r.GetStatus())
	}
	r := New(st, DefaultPolicy()).Answer(&pb.Request{Op: pb.Op_OP_LIST, Length: 19})
	if r.GetStatus() != 2 || len(r.GetEntries()) != 2 {
		t.Errorf("19-byte budget: %d entries", r.GetStatus())
	}
	r = New(st, DefaultPolicy()).Answer(&pb.Request{Op: pb.Op_OP_LIST, Offset: 2})
	if r.GetStatus() != 1 || r.GetEntries()[0].GetName() != "ccc" {
		t.Errorf("from index 2: %v", r.GetEntries())
	}
}

func TestUnknownOpIsENOSYS(t *testing.T) {
	if r := New(&fakeStore{}, DefaultPolicy()).Answer(&pb.Request{Op: 99}); r.GetStatus() != -int32(syscall.ENOSYS) {
		t.Fatalf("status %d", r.GetStatus())
	}
}

func TestErrnoMapping(t *testing.T) {
	cases := map[error]syscall.Errno{
		fs.ErrNotExist:                  syscall.ENOENT,
		fs.ErrExist:                     syscall.EEXIST,
		fs.ErrPermission:                syscall.EACCES,
		errors.New("path escapes root"): syscall.EACCES,
		syscall.ENOTEMPTY:               syscall.ENOTEMPTY,
		errors.New("something else"):    syscall.EIO,
	}
	for err, want := range cases {
		if got := errno(err); got != -int32(want) {
			t.Errorf("%v: %d, want %d", err, got, -int32(want))
		}
	}
	if errno(nil) != 0 {
		t.Error("nil is not success")
	}
}

func TestUtils(t *testing.T) {
	if clean("/") != "." || clean("/a/b/") != "a/b" {
		t.Error("clean")
	}
	if modeOf(fs.ModeDir|0o755) != 0o040755 || modeOf(fs.ModeSymlink|0o777) != 0o120777 || modeOf(0o644) != 0o100644 {
		t.Error("modeOf")
	}
	if !withinFile(0, 10, 0) || withinFile(math.MaxInt64, 1, 100) || !withinFile(90, 10, 100) {
		t.Error("withinFile")
	}
	if _, ok := offsetOf(math.MaxInt64 + 1); ok {
		t.Error("offsetOf accepted a negative")
	}
}

func BenchmarkClean(b *testing.B) {
	for b.Loop() {
		clean("/usr/lib/go/pkg/tool")
	}
}

func BenchmarkModeOf(b *testing.B) {
	for b.Loop() {
		modeOf(fs.ModeDir | 0o755)
	}
}

func BenchmarkErrno(b *testing.B) {
	for b.Loop() {
		errno(fs.ErrNotExist)
	}
}

func BenchmarkWithinFile(b *testing.B) {
	for b.Loop() {
		withinFile(1<<20, 4096, 4<<30)
	}
}

func BenchmarkOffsetOf(b *testing.B) {
	for b.Loop() {
		offsetOf(1 << 40)
	}
}

func TestChmodSetsPermissionBits(t *testing.T) {
	st := &fakeStore{}
	r := New(st, DefaultPolicy()).Answer(&pb.Request{Op: pb.Op_OP_CHMOD, Path: "/db", Mode: 0o600})
	if r.GetStatus() != 0 || st.called != "chmod" || st.mode != 0o600 {
		t.Fatalf("chmod: status %d, store %q mode %o", r.GetStatus(), st.called, st.mode)
	}
}

func TestChmodRefusesSpecialBits(t *testing.T) {
	for _, mode := range []uint32{0o4755, 0o2755, 0o1777, 0o100644} {
		st := &fakeStore{}
		r := New(st, DefaultPolicy()).Answer(&pb.Request{Op: pb.Op_OP_CHMOD, Path: "/x", Mode: mode})
		if r.GetStatus() != -int32(syscall.EPERM) || st.called != "" {
			t.Errorf("mode %o: status %d, store %q; want EPERM before the store", mode, r.GetStatus(), st.called)
		}
	}
}
