package logfile

import (
	"bytes"
	"errors"
	"io"
	"strings"
	"sync"
	"testing"
)

// fakeStore is an in-memory filesystem with the three operations this needs.
//
// A fake rather than a temporary directory because the point of the tests is
// the rotation *policy* — when it happens, what it leaves behind, what it
// does when rename fails — and a real filesystem makes the last of those
// hard to arrange.
type fakeStore struct {
	mu        sync.Mutex
	files     map[string]*bytes.Buffer
	failRenam bool
}

func newStore() *fakeStore {
	return &fakeStore{files: map[string]*bytes.Buffer{}}
}

type handle struct {
	store *fakeStore
	path  string
}

func (h handle) Write(p []byte) (int, error) {
	h.store.mu.Lock()
	defer h.store.mu.Unlock()
	return h.store.files[h.path].Write(p)
}

func (h handle) Close() error { return nil }

func (s *fakeStore) Append(path string) (io.WriteCloser, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.files[path] == nil {
		s.files[path] = &bytes.Buffer{}
	}
	return handle{store: s, path: path}, nil
}

func (s *fakeStore) Size(path string) int64 {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.files[path] == nil {
		return 0
	}
	return int64(s.files[path].Len())
}

func (s *fakeStore) Rename(from, to string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.failRenam {
		return errors.New("rename refused")
	}
	s.files[to] = s.files[from]
	delete(s.files, from)
	return nil
}

func (s *fakeStore) Remove(path string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	delete(s.files, path)
	return nil
}

func TestItWritesWhatItIsGiven(t *testing.T) {
	store := newStore()
	w, err := New(store, "/var/log/httpd.log", 1024)
	if err != nil {
		t.Fatalf("New: %v", err)
	}
	if _, err := w.Write([]byte("hello\n")); err != nil {
		t.Fatalf("Write: %v", err)
	}
	if got := store.files["/var/log/httpd.log"].String(); got != "hello\n" {
		t.Fatalf("log holds %q", got)
	}
}

// The cap is enforced *before* the write that would cross it, so the file is
// never over its bound — not even briefly, which on a service that logs once
// an hour would be an hour.
func TestItRotatesBeforeCrossingTheCapNotAfter(t *testing.T) {
	store := newStore()
	w, _ := New(store, "/var/log/x.log", 10)
	if _, err := w.Write([]byte("12345678")); err != nil {
		t.Fatalf("Write: %v", err)
	}
	if store.files["/var/log/x.log"].Len() != 8 {
		t.Fatalf("after the first write the log is %d bytes", store.files["/var/log/x.log"].Len())
	}
	// This one would make 13 > 10, so it rotates first.
	if _, err := w.Write([]byte("abcde")); err != nil {
		t.Fatalf("Write: %v", err)
	}
	if got := store.files["/var/log/x.log"].String(); got != "abcde" {
		t.Fatalf("the new log holds %q, want just the second write", got)
	}
	if got := store.files["/var/log/x.log.1"].String(); got != "12345678" {
		t.Fatalf("the rotated log holds %q", got)
	}
}

// Exactly one rotated file is kept: a crash loop must not be able to fill
// the disk with history.
func TestOnlyOneRotatedFileIsKept(t *testing.T) {
	store := newStore()
	w, _ := New(store, "/var/log/x.log", 4)
	for i := 0; i < 10; i++ {
		if _, err := w.Write([]byte("abcd")); err != nil {
			t.Fatalf("Write %d: %v", i, err)
		}
	}
	for name := range store.files {
		if strings.HasSuffix(name, ".2") || strings.HasSuffix(name, ".3") {
			t.Fatalf("a second generation appeared: %s", name)
		}
	}
	if len(store.files) != 2 {
		t.Fatalf("files = %d, want the log and one rotation", len(store.files))
	}
}

// An existing log's size is counted, so a restart cannot grow one past its
// cap by forgetting what is already there.
func TestAnExistingLogsSizeIsCounted(t *testing.T) {
	store := newStore()
	store.files["/var/log/x.log"] = bytes.NewBufferString("already here")
	w, _ := New(store, "/var/log/x.log", 16)
	if _, err := w.Write([]byte("more")); err != nil {
		t.Fatalf("Write: %v", err)
	}
	// 12 + 4 = 16, which is not over 16, so no rotation yet.
	if _, rotated := store.files["/var/log/x.log.1"]; rotated {
		t.Fatal("it rotated at exactly the cap rather than past it")
	}
	if _, err := w.Write([]byte("x")); err != nil {
		t.Fatalf("Write: %v", err)
	}
	if _, rotated := store.files["/var/log/x.log.1"]; !rotated {
		t.Fatal("it did not rotate when the cap was crossed")
	}
}

// **A log that cannot rotate must keep taking output.** This runs under
// PID 1: losing a service's log because a rename failed would hide the
// failure that is probably the reason the rename failed.
func TestAFailedRotationKeepsWriting(t *testing.T) {
	store := newStore()
	store.failRenam = true
	w, _ := New(store, "/var/log/x.log", 4)
	if _, err := w.Write([]byte("abcd")); err != nil {
		t.Fatalf("first Write: %v", err)
	}
	if _, err := w.Write([]byte("efgh")); err != nil {
		t.Fatalf("a write after a failed rotation returned %v, want it to continue", err)
	}
	if got := store.files["/var/log/x.log"].String(); !strings.Contains(got, "efgh") {
		t.Fatalf("output was lost: log holds %q", got)
	}
}

// Two goroutines write without interleaving inside a line, because a
// service's stdout and stderr both land here.
func TestConcurrentWritesDoNotTearALine(t *testing.T) {
	store := newStore()
	w, _ := New(store, "/var/log/x.log", 1<<20)
	var wg sync.WaitGroup
	for i := 0; i < 8; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for j := 0; j < 50; j++ {
				_, _ = w.Write([]byte("aaaaaaaaaa\n"))
			}
		}()
	}
	wg.Wait()
	for _, line := range strings.Split(strings.TrimSuffix(store.files["/var/log/x.log"].String(), "\n"), "\n") {
		if line != "aaaaaaaaaa" {
			t.Fatalf("a torn line: %q", line)
		}
	}
}

func BenchmarkWrite(b *testing.B) {
	store := newStore()
	w, _ := New(store, "/var/log/x.log", 1<<30)
	line := []byte("a line of service output\n")
	for b.Loop() {
		_, _ = w.Write(line)
	}
}
