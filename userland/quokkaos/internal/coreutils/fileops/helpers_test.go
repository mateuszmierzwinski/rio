package fileops

import (
	"context"
	"io"
	"io/fs"
	"strings"
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// want checks one run's status, standard output and standard error.
func want(t *testing.T, r coretest.Result, status int, out, errOut string) {
	t.Helper()
	if r.Status != status || r.Out != out || r.Err != errOut {
		t.Fatalf("got status %d out %q err %q; want %d %q %q", r.Status, r.Out, r.Err, status, out, errOut)
	}
}

// wantStatus checks only a run's status, printing everything on failure.
func wantStatus(t *testing.T, r coretest.Result, status int) {
	t.Helper()
	if r.Status != status {
		t.Fatalf("status %d, want %d (out %q err %q)", r.Status, status, r.Out, r.Err)
	}
}

// lstat is a path's own info, failing the test when it is missing.
func lstat(t *testing.T, b *coretest.Bench, p string) fs.FileInfo {
	t.Helper()
	fi, err := b.FS.Lstat(p)
	if err != nil {
		t.Fatalf("%s: %v", p, err)
	}
	return fi
}

// modeOf is a path's Unix permission bits.
func modeOf(t *testing.T, b *coretest.Bench, p string) uint32 {
	t.Helper()
	return fromFileMode(lstat(t, b, p).Mode())
}

// metaOf is a path's owner and times.
func metaOf(t *testing.T, b *coretest.Bench, p string) coreutils.FileMeta {
	t.Helper()
	return coreutils.MetaOf(lstat(t, b, p))
}

func TestToolsNamesEveryCommand(t *testing.T) {
	names := []string{"cp", "mv", "rm", "mkdir", "rmdir", "touch", "chmod", "chown", "chgrp", "ln", "link", "unlink",
		"install", "dd", "sync"}
	tools := Tools()
	for _, n := range names {
		if tools[n] == nil {
			t.Errorf("%s is missing", n)
		}
	}
	if len(tools) != len(names) {
		t.Errorf("%d tools", len(tools))
	}
}

// canceled is a context that has already ended.
func canceled() context.Context {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	return ctx
}

// envOf is an Env over the bench, its output discarded.
func envOf(b *coretest.Bench) *coreutils.Env {
	return &coreutils.Env{Stdin: strings.NewReader(""), Stdout: io.Discard, Stderr: io.Discard, Environ: b.Environ,
		FS: b.FS, Sys: b.Sys}
}

// stringsBuilder is a strings.Builder usable as an io.Writer by pointer.
type stringsBuilder = strings.Builder

// failingChown is a MemFS whose ownership changes are refused (EPERM).
type failingChown struct{ *coretest.MemFS }

// Chown is refused.
func (failingChown) Chown(string, int, int) error { return syscall.EPERM }

// Lchown is refused.
func (failingChown) Lchown(string, int, int) error { return syscall.EPERM }

// tickingSys is a fake machine whose clock moves step on every reading.
type tickingSys struct {
	*coretest.Sys
	step time.Duration
}

// Now advances the clock and reads it.
func (s tickingSys) Now() time.Time {
	s.Clock = s.Clock.Add(s.step)
	return s.Clock
}

// flakyReader fails its first reads, then gives data.
type flakyReader struct {
	data     string
	failures int
}

// Read fails while failures last, then reads the data.
func (f *flakyReader) Read(p []byte) (int, error) {
	if f.failures > 0 {
		f.failures--
		return 0, syscall.EIO
	}
	if f.data == "" {
		return 0, io.EOF
	}
	n := copy(p, f.data)
	f.data = f.data[n:]
	return n, nil
}
