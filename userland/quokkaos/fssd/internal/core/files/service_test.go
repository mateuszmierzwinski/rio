package files

import (
	"context"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares/sharestest"
)

var (
	ctx   = context.Background()
	alice = auth.Principal{User: "alice"}
	bob   = auth.Principal{User: "bob"}
	eve   = auth.Principal{User: "eve"}
)

func newFiles(t *testing.T, maxPut int64) (Service, string) {
	t.Helper()
	root := t.TempDir()
	_ = os.WriteFile(filepath.Join(root, "a.txt"), []byte("hello"), 0o600)
	d := sharestest.New()
	d.Add("media", root, map[string]fsys.Perm{"alice": fsys.PermWrite, "bob": fsys.PermRead})
	return New(d, maxPut), root
}

func TestListOpenAndShares(t *testing.T) {
	s, _ := newFiles(t, 1<<20)
	v, _ := s.Shares(ctx, bob)
	if len(v) != 1 {
		t.Fatal("Shares")
	}
	l, err := s.List(ctx, bob, "media", "/")
	if err != nil || l.Perm != fsys.PermRead || len(l.Entries) != 1 || l.Path != "" {
		t.Fatalf("%+v %v", l, err)
	}
	f, info, err := s.Open(ctx, bob, "media", "a.txt")
	if err != nil || info.Size != 5 {
		t.Fatal(err)
	}
	_ = f.Close()
	if _, _, err := s.Open(ctx, eve, "media", "a.txt"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("eve read")
	}
	if _, err := s.List(ctx, bob, "media", "../x"); !errors.Is(err, fsys.ErrInvalidName) {
		t.Fatal("escape listed")
	}
	if _, _, err := s.Open(ctx, bob, "media", "nope"); !errors.Is(err, fsys.ErrNotFound) {
		t.Fatal("missing")
	}
}

func TestWritesNeedWriteGrant(t *testing.T) {
	s, root := newFiles(t, 1<<20)
	if err := s.Mkdir(ctx, bob, "media", "d"); !errors.Is(err, fsys.ErrReadOnly) {
		t.Fatal("bob mkdir")
	}
	if _, err := s.Put(ctx, bob, "media", "b.txt", strings.NewReader("x")); !errors.Is(err, fsys.ErrReadOnly) {
		t.Fatal("bob put")
	}
	if err := s.Mkdir(ctx, alice, "media", "d"); err != nil {
		t.Fatal(err)
	}
	if err := s.Rename(ctx, alice, "media", "a.txt", "d/a.txt"); err != nil {
		t.Fatal(err)
	}
	if err := s.Delete(ctx, alice, "media", "d"); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(root, "d")); !os.IsNotExist(err) {
		t.Fatal("not deleted")
	}
	for _, f := range []func() error{
		func() error { return s.Mkdir(ctx, eve, "media", "x") },
		func() error { return s.Rename(ctx, eve, "media", "a", "b") },
		func() error { return s.Delete(ctx, eve, "media", "a") },
		func() error { _, err := s.Put(ctx, eve, "media", "a", strings.NewReader("")); return err },
		func() error { _, err := s.List(ctx, eve, "media", ""); return err },
	} {
		if !errors.Is(f(), shares.ErrNoShare) {
			t.Fatal("eve allowed")
		}
	}
}

func TestPutStreamsAndCaps(t *testing.T) {
	s, root := newFiles(t, 10)
	n, err := s.Put(ctx, alice, "media", "b.txt", strings.NewReader("0123456789"))
	if err != nil || n != 10 {
		t.Fatalf("%d %v", n, err)
	}
	if _, err := s.Put(ctx, alice, "media", "a.txt", strings.NewReader("0123456789X")); !errors.Is(err, ErrTooLarge) {
		t.Fatalf("err = %v", err)
	}
	b, _ := os.ReadFile(filepath.Join(root, "a.txt"))
	if string(b) != "hello" {
		t.Fatal("an oversized upload replaced the file")
	}
}

// failingReader fails midway, as a dropped connection does.
type failingReader struct{ n int }

func (r *failingReader) Read(p []byte) (int, error) {
	if r.n == 0 {
		return 0, io.ErrUnexpectedEOF
	}
	r.n--
	p[0] = 'x'
	return 1, nil
}

func TestPutAbortsOnBrokenBodyAndCancel(t *testing.T) {
	s, root := newFiles(t, 1<<20)
	if _, err := s.Put(ctx, alice, "media", "a.txt", &failingReader{n: 3}); err == nil {
		t.Fatal("broken body committed")
	}
	c, cancel := context.WithCancel(ctx)
	cancel()
	if _, err := s.Put(c, alice, "media", "a.txt", strings.NewReader("new")); err == nil {
		t.Fatal("cancelled upload committed")
	}
	b, _ := os.ReadFile(filepath.Join(root, "a.txt"))
	if string(b) != "hello" {
		t.Fatal("old file replaced")
	}
}
