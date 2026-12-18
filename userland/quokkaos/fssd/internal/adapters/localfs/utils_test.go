package localfs

import (
	"errors"
	"io"
	"os"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

func TestMapErr(t *testing.T) {
	if mapErr(nil) != nil {
		t.Fatal("nil")
	}
	if !errors.Is(mapErr(&os.PathError{Op: "open", Path: "/srv/x", Err: syscall.ENOENT}), fsys.ErrNotFound) {
		t.Fatal("ENOENT")
	}
	if !errors.Is(mapErr(syscall.ENOSPC), fsys.ErrNoSpace) {
		t.Fatal("ENOSPC")
	}
	if mapErr(errors.New("weird /host/path")) != fsys.ErrIO {
		t.Fatal("unknown must hide the message")
	}
	if mapErr(fsys.ErrExists) != fsys.ErrExists {
		t.Fatal("passthrough")
	}
	if mapErrKeepEOF(io.EOF) != io.EOF {
		t.Fatal("EOF")
	}
}

func TestSplitClean(t *testing.T) {
	if splitClean("") != nil || len(splitClean("a/b")) != 2 {
		t.Fatal("splitClean")
	}
}

func BenchmarkMapErr(b *testing.B) {
	err := &os.PathError{Op: "open", Path: "/x", Err: syscall.ENOENT}
	for b.Loop() {
		_ = mapErr(err)
	}
}

func BenchmarkSplitClean(b *testing.B) {
	for b.Loop() {
		_ = splitClean("photos/2026/holiday/a.jpg")
	}
}

func BenchmarkInfoOf(b *testing.B) {
	st, _ := os.Stat(".")
	for b.Loop() {
		_ = infoOf("x", st)
	}
}

func BenchmarkMapErrKeepEOF(b *testing.B) {
	for b.Loop() {
		_ = mapErrKeepEOF(io.EOF)
	}
}

func BenchmarkIsFsysErr(b *testing.B) {
	for b.Loop() {
		_ = isFsysErr(fsys.ErrIO)
	}
}
