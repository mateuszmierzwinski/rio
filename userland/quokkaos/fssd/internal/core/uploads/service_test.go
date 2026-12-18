package uploads

import (
	"bytes"
	"context"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares/sharestest"
)

type memJournal struct {
	mu   sync.Mutex
	recs []Record
	fail bool
}

func (j *memJournal) Load() ([]Record, error) { return j.recs, nil }
func (j *memJournal) Save(r []Record) error {
	j.mu.Lock()
	defer j.mu.Unlock()
	if j.fail {
		return errors.New("disk full")
	}
	j.recs = r
	return nil
}

type fakeClock struct {
	mu  sync.Mutex
	now time.Time
}

func (c *fakeClock) Now() time.Time {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.now
}

var (
	ctx   = context.Background()
	alice = auth.Principal{User: "alice"}
	bob   = auth.Principal{User: "bob"}
)

type fx struct {
	svc   Service
	root  string
	j     *memJournal
	clock *fakeClock
	dir   *sharestest.Directory
}

func newFx(t *testing.T) fx {
	t.Helper()
	root := t.TempDir()
	_ = os.Mkdir(filepath.Join(root, "in"), 0o755)
	d := sharestest.New()
	d.Add("media", root, map[string]fsys.Perm{"alice": fsys.PermWrite, "bob": fsys.PermRead})
	d.Add("bobs", t.TempDir(), map[string]fsys.Perm{"bob": fsys.PermWrite})
	j := &memJournal{}
	c := &fakeClock{now: time.Unix(1_800_000_000, 0)}
	p := DefaultPolicy()
	p.ChunkSize = 4
	s, err := New(d, j, c, p)
	if err != nil {
		t.Fatal(err)
	}
	return fx{svc: s, root: root, j: j, clock: c, dir: d}
}

func put(f fx, who auth.Principal, id string, start, end, total int64, body string) (Status, error) {
	return f.svc.Put(ctx, who, id, start, end, total, strings.NewReader(body))
}

func TestOutOfOrderUploadCommits(t *testing.T) {
	f := newFx(t)
	st, err := f.svc.Begin(ctx, alice, "media", "in/x.bin", 10)
	if err != nil || st.ChunkSize != 4 || st.Received != 0 {
		t.Fatalf("%+v %v", st, err)
	}
	if _, err := put(f, alice, st.ID, 8, 9, 10, "89"); err != nil {
		t.Fatal(err)
	}
	if err := f.svc.Complete(ctx, alice, st.ID); !errors.Is(err, ErrIncomplete) {
		t.Fatal("incomplete committed")
	}
	_, _ = put(f, alice, st.ID, 0, 3, 10, "0123")
	_, _ = put(f, alice, st.ID, 0, 3, 10, "0123") // a resend
	got, err := put(f, alice, st.ID, 4, 7, 10, "4567")
	if err != nil || !got.Complete || len(got.Ranges) != 1 || got.Received != 10 {
		t.Fatalf("%+v %v", got, err)
	}
	if err := f.svc.Complete(ctx, alice, st.ID); err != nil {
		t.Fatal(err)
	}
	b, _ := os.ReadFile(filepath.Join(f.root, "in", "x.bin"))
	if string(b) != "0123456789" {
		t.Fatalf("%q", b)
	}
	if _, err := f.svc.Status(alice, st.ID); !errors.Is(err, ErrNotFound) {
		t.Fatal("record kept after completion")
	}
}

func TestRangeAbuseRefused(t *testing.T) {
	f := newFx(t)
	st, _ := f.svc.Begin(ctx, alice, "media", "in/x.bin", 10)
	bad := [][3]int64{{0, 4, 10}, {1, 4, 10}, {2, 5, 10}, {-4, -1, 10}, {8, 10, 10}, {8, 9, 11}, {4, 3, 10}, {12, 15, 10}}
	for _, r := range bad {
		if _, err := put(f, alice, st.ID, r[0], r[1], r[2], strings.Repeat("x", int(r[1]-r[0]+1))); !errors.Is(err, ErrBadRange) {
			t.Errorf("range %v err = %v", r, err)
		}
	}
	if _, err := put(f, alice, st.ID, 0, 3, 10, "012"); !errors.Is(err, ErrShortChunk) {
		t.Fatal("short body accepted")
	}
	if _, err := put(f, alice, st.ID, 0, 3, 10, "01234"); !errors.Is(err, ErrShortChunk) {
		t.Fatal("long body accepted")
	}
	if s, _ := f.svc.Status(alice, st.ID); s.Received != 0 {
		t.Fatal("a refused chunk was marked")
	}
}

func TestUploadsBoundToTheirUser(t *testing.T) {
	f := newFx(t)
	st, _ := f.svc.Begin(ctx, alice, "media", "in/x.bin", 4)
	if _, err := f.svc.Status(bob, st.ID); !errors.Is(err, ErrNotFound) {
		t.Fatal("bob sees alice's upload")
	}
	if _, err := put(f, bob, st.ID, 0, 3, 4, "abcd"); !errors.Is(err, ErrNotFound) {
		t.Fatal("bob wrote into alice's upload")
	}
	if err := f.svc.Complete(ctx, bob, st.ID); !errors.Is(err, ErrNotFound) {
		t.Fatal("bob completed")
	}
	if err := f.svc.Abort(ctx, bob, st.ID); !errors.Is(err, ErrNotFound) {
		t.Fatal("bob aborted")
	}
	if _, err := f.svc.Status(auth.Principal{}, st.ID); !errors.Is(err, ErrNotFound) {
		t.Fatal("anonymous")
	}
}

func TestBeginRefusals(t *testing.T) {
	f := newFx(t)
	cases := []struct {
		who   auth.Principal
		share string
		path  string
		size  int64
		want  error
	}{
		{alice, "media", "in/x", -1, ErrBadSize},
		{alice, "media", "in/x", maxUploadSize + 1, ErrBadSize},
		{alice, "media", "in/x", 1 << 60 >> 20, ErrNoSpace},
		{alice, "media", "", 1, ErrBadPath},
		{alice, "media", "../x", 1, ErrBadPath},
		{alice, "media", ".fssd/stage/x", 1, ErrBadPath},
		{alice, "media", "missing/x", 1, ErrBadPath},
		{alice, "media", "in", 1, ErrBadPath},
		{bob, "media", "in/x", 1, fsys.ErrReadOnly},
	}
	for _, c := range cases {
		if _, err := f.svc.Begin(ctx, c.who, c.share, c.path, c.size); !errors.Is(err, c.want) {
			t.Errorf("%+v err = %v", c, err)
		}
	}
}

func TestTooManyUploads(t *testing.T) {
	f := newFx(t)
	for range DefaultPolicy().MaxPerUser {
		if _, err := f.svc.Begin(ctx, alice, "media", "in/x", 1); err != nil {
			t.Fatal(err)
		}
	}
	if _, err := f.svc.Begin(ctx, alice, "media", "in/x", 1); !errors.Is(err, ErrTooMany) {
		t.Fatal("per-user cap")
	}
	if _, err := f.svc.Begin(ctx, bob, "bobs", "x", 1); err != nil {
		t.Fatal("another user is not limited by alice's uploads")
	}
}

func TestAbortSweepAndJournal(t *testing.T) {
	f := newFx(t)
	a, _ := f.svc.Begin(ctx, alice, "media", "in/a", 4)
	_, _ = put(f, alice, a.ID, 0, 3, 4, "abcd")
	if len(f.j.recs) != 1 || CountBits(f.j.recs[0].Received) != 1 {
		t.Fatal("not journalled")
	}
	// A restart resumes from the journal.
	p := DefaultPolicy()
	p.ChunkSize = 4
	again, _ := New(f.dir, f.j, f.clock, p)
	if s, err := again.Status(alice, a.ID); err != nil || !s.Complete {
		t.Fatalf("resume: %+v %v", s, err)
	}
	if err := f.svc.Abort(ctx, alice, a.ID); err != nil {
		t.Fatal(err)
	}
	stage, _ := os.ReadDir(filepath.Join(f.root, fsys.ReservedName, "stage"))
	if len(stage) != 0 {
		t.Fatal("abort left staged bytes")
	}
	_, _ = f.svc.Begin(ctx, alice, "media", "in/b", 4)
	f.clock.mu.Lock()
	f.clock.now = f.clock.now.Add(25 * time.Hour)
	f.clock.mu.Unlock()
	if n := f.svc.Sweep(ctx); n != 1 || len(f.j.recs) != 0 {
		t.Fatalf("swept %d", n)
	}
}

func TestJournalFailureRollsBack(t *testing.T) {
	f := newFx(t)
	f.j.fail = true
	if _, err := f.svc.Begin(ctx, alice, "media", "in/a", 4); !errors.Is(err, ErrJournal) {
		t.Fatal("journal failure ignored")
	}
	f.j.fail = false
	if _, err := f.svc.Begin(ctx, alice, "media", "in/a", 0); err != nil {
		t.Fatal(err)
	}
}

func TestCorruptJournalRecordsDropped(t *testing.T) {
	j := &memJournal{recs: []Record{{ID: "../x", ChunkSize: 4}, {ID: "ok", ChunkSize: 0}, {ID: "fine", Size: 8, ChunkSize: 4, Received: []uint64{0}}}}
	s, _ := New(sharestest.New(), j, &fakeClock{}, DefaultPolicy())
	if len(s.(*service).records) != 1 {
		t.Fatal("bad journal records accepted")
	}
}

func TestEmptyFileUpload(t *testing.T) {
	f := newFx(t)
	st, _ := f.svc.Begin(ctx, alice, "media", "in/empty", 0)
	if err := f.svc.Complete(ctx, alice, st.ID); err != nil {
		t.Fatal(err)
	}
	if b, err := os.ReadFile(filepath.Join(f.root, "in", "empty")); err != nil || !bytes.Equal(b, nil) {
		t.Fatal("empty file")
	}
}

func TestConcurrentChunks(t *testing.T) {
	f := newFx(t)
	st, _ := f.svc.Begin(ctx, alice, "media", "in/c", 64)
	var wg sync.WaitGroup
	for i := int64(0); i < 16; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			_, _ = put(f, alice, st.ID, i*4, i*4+3, 64, "abcd")
		}()
	}
	wg.Wait()
	if err := f.svc.Complete(ctx, alice, st.ID); err != nil {
		t.Fatal(err)
	}
}

// closeFailTree is a Tree whose staged files take writes but fail to close.
type closeFailTree struct {
	fsys.Tree
	st *closeFailStaged
}

func (t closeFailTree) Stage(string) (fsys.Staged, error) { return t.st, nil }

type closeFailStaged struct {
	fsys.Staged
	wrote int
}

func (s *closeFailStaged) WriteAt(p []byte, _ int64) (int, error) {
	s.wrote += len(p)
	return len(p), nil
}
func (s *closeFailStaged) Close() error { return errCloseFailed }

var errCloseFailed = errors.New("close failed")

func TestWriteChunkFailsWhenTheStagedFileDoesNotClose(t *testing.T) {
	st := &closeFailStaged{}
	err := writeChunk(closeFailTree{st: st}, "k", 0, 4, strings.NewReader("abcd"))
	if !errors.Is(err, errCloseFailed) {
		t.Fatalf("err = %v, want the close error", err)
	}
	if st.wrote != 4 {
		t.Fatalf("wrote %d bytes, want 4", st.wrote)
	}
}

func TestWriteChunkShortBodyWinsOverCloseError(t *testing.T) {
	err := writeChunk(closeFailTree{st: &closeFailStaged{}}, "k", 0, 4, strings.NewReader("ab"))
	if !errors.Is(err, ErrShortChunk) {
		t.Fatalf("err = %v, want ErrShortChunk", err)
	}
}
