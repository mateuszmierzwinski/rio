package fsadapter

import (
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// **The root of "/" is the case that broke it.** The guard compares against
// `root + "/"`, which for a root of `/` is `//` — a prefix no path has, so
// every request was refused as leaving the root. It passed on this
// workstation because the test root was a long temporary directory; the
// board serves `/`, which is the one value that fails. So this is tested
// first and explicitly.
func TestServingTheWholeFilesystemAcceptsOrdinaryPaths(t *testing.T) {
	a := New("/", false)
	if _, err := a.Stat("/"); err != nil {
		t.Fatalf("a root of \"/\" refused \"/\": %v", err)
	}
}

func TestATraversalCannotLeaveASubdirectoryRoot(t *testing.T) {
	root := t.TempDir()
	outside := filepath.Join(filepath.Dir(root), "outside.txt")
	if err := os.WriteFile(outside, []byte("secret"), 0o600); err != nil {
		t.Fatal(err)
	}
	a := New(root, false)
	for _, p := range []string{
		"/../outside.txt",
		"/../../outside.txt",
		"/sub/../../outside.txt",
		"/./../outside.txt",
	} {
		if _, err := a.Open(p); err == nil {
			t.Fatalf("%q reached outside the root", p)
		}
	}
}

// A traversal PUT must not create a file outside the root either — the
// write path is the one that matters, and it resolves separately.
func TestATraversalPutWritesNothingOutside(t *testing.T) {
	root := t.TempDir()
	target := filepath.Join(filepath.Dir(root), "escaped.txt")
	a := New(root, false)
	w, err := a.Create("/../escaped.txt")
	if err == nil {
		_, _ = io.WriteString(w, "x")
		_ = w.Close()
	}
	if _, statErr := os.Stat(target); statErr == nil {
		t.Fatal("a traversal PUT created a file outside the root")
	}
}

// An error must not tell the client where the service is rooted: the path of
// a failed traversal is exactly what a prober is after.
func TestAnErrorDoesNotNameTheServersRoot(t *testing.T) {
	root := t.TempDir()
	a := New(root, false)
	_, err := a.Stat("/nope")
	if err == nil {
		t.Fatal("stat of a missing file succeeded")
	}
	if strings.Contains(err.Error(), root) {
		t.Fatalf("the error leaked the root: %v", err)
	}
}

func TestListAndStatAgreeWithWhatWasWritten(t *testing.T) {
	root := t.TempDir()
	if err := os.WriteFile(filepath.Join(root, "a.txt"), []byte("abcd"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.Mkdir(filepath.Join(root, "d"), 0o755); err != nil {
		t.Fatal(err)
	}
	a := New(root, true)
	entries, err := a.List("/")
	if err != nil {
		t.Fatal(err)
	}
	if len(entries) != 2 {
		t.Fatalf("listed %d entries", len(entries))
	}
	info, err := a.Stat("/a.txt")
	if err != nil {
		t.Fatal(err)
	}
	if info.Size != 4 || info.IsDir {
		t.Fatalf("stat said %+v", info)
	}
	if info.Digest == "-" || len(info.Digest) != 64 {
		t.Fatalf("a digest was asked for and came back %q", info.Digest)
	}
}

// With digests off, STAT must say so rather than report an empty hash that a
// client would compare equal to another file's.
func TestWithoutDigestsTheFieldIsAnExplicitDash(t *testing.T) {
	root := t.TempDir()
	if err := os.WriteFile(filepath.Join(root, "a.txt"), []byte("abcd"), 0o644); err != nil {
		t.Fatal(err)
	}
	info, err := New(root, false).Stat("/a.txt")
	if err != nil {
		t.Fatal(err)
	}
	if info.Digest != "-" {
		t.Fatalf("digest was %q", info.Digest)
	}
}

func TestADirectoryReportsItsModeBit(t *testing.T) {
	root := t.TempDir()
	if err := os.Mkdir(filepath.Join(root, "d"), 0o755); err != nil {
		t.Fatal(err)
	}
	info, err := New(root, false).Stat("/d")
	if err != nil {
		t.Fatal(err)
	}
	if !info.IsDir || info.Mode&0040000 == 0 {
		t.Fatalf("a directory reported mode %o, IsDir %v", info.Mode, info.IsDir)
	}
}
