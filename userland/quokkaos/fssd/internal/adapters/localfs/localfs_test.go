package localfs

import (
	"errors"
	"io"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

func newTree(t *testing.T, perm fsys.Perm) (fsys.Tree, string) {
	t.Helper()
	dir := t.TempDir()
	tr, err := New(dir, perm)
	if err != nil {
		t.Fatal(err)
	}
	return tr, dir
}

func writeAll(t *testing.T, w fsys.WriteFile, s string) {
	t.Helper()
	if _, err := io.WriteString(w, s); err != nil {
		t.Fatal(err)
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
}

func readAll(t *testing.T, tr fsys.Tree, name string) string {
	t.Helper()
	f, err := tr.Open(name)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = f.Close() }()
	b, _ := io.ReadAll(f)
	return string(b)
}

func TestCreateIsAtomic(t *testing.T) {
	tr, dir := newTree(t, fsys.PermWrite)
	w, err := tr.Create("a.txt")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := io.WriteString(w, "half"); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(dir, "a.txt")); !os.IsNotExist(err) {
		t.Fatal("file visible before Close")
	}
	if err := w.Close(); err != nil {
		t.Fatal(err)
	}
	if readAll(t, tr, "a.txt") != "half" {
		t.Fatal("content")
	}
	w, _ = tr.Create("a.txt")
	_, _ = io.WriteString(w, "never")
	_ = w.Abort()
	if readAll(t, tr, "a.txt") != "half" {
		t.Fatal("Abort replaced the file")
	}
}

func TestAppendResumes(t *testing.T) {
	tr, _ := newTree(t, fsys.PermWrite)
	w, _ := tr.Append("r.bin", 0)
	writeAll(t, w, "hello world")
	w, err := tr.Append("r.bin", 5)
	if err != nil {
		t.Fatal(err)
	}
	writeAll(t, w, "!")
	if got := readAll(t, tr, "r.bin"); got != "hello!" {
		t.Fatalf("got %q", got)
	}
	if _, err := tr.Append("r.bin", 99); !errors.Is(err, fsys.ErrBadOffset) {
		t.Fatalf("offset past the end: %v", err)
	}
	if _, err := tr.Append("missing", 3); !errors.Is(err, fsys.ErrNotFound) {
		t.Fatalf("err %v", err)
	}
}

func TestReadOnlyRefusesEveryWrite(t *testing.T) {
	tr, dir := newTree(t, fsys.PermRead)
	_ = os.WriteFile(filepath.Join(dir, "f"), []byte("x"), 0o644)
	checks := map[string]error{}
	_, checks["create"] = tr.Create("n")
	_, checks["append"] = tr.Append("f", 0)
	checks["mkdir"] = tr.Mkdir("d")
	checks["mkdirall"] = tr.MkdirAll("d/e")
	checks["remove"] = tr.Remove("f")
	checks["removeall"] = tr.RemoveAll("f")
	checks["rename"] = tr.Rename("f", "g")
	_, checks["stage"] = tr.Stage("k")
	for op, err := range checks {
		if !errors.Is(err, fsys.ErrReadOnly) {
			t.Errorf("%s: %v", op, err)
		}
	}
	if readAll(t, tr, "f") != "x" {
		t.Fatal("read failed")
	}
}

func TestSymlinksAreNeverFollowed(t *testing.T) {
	tr, dir := newTree(t, fsys.PermWrite)
	outside := t.TempDir()
	_ = os.WriteFile(filepath.Join(outside, "secret"), []byte("s"), 0o600)
	_ = os.Symlink(outside, filepath.Join(dir, "out"))
	_ = os.Symlink(filepath.Join(outside, "secret"), filepath.Join(dir, "s"))
	if _, err := tr.Open("out/secret"); !errors.Is(err, fsys.ErrNotFound) {
		t.Fatalf("followed dir link: %v", err)
	}
	if _, err := tr.Open("s"); !errors.Is(err, fsys.ErrNotFound) {
		t.Fatalf("followed file link: %v", err)
	}
	if _, err := tr.Create("out/new"); err == nil {
		t.Fatal("wrote through a link")
	}
	if _, err := tr.Append("s", 0); err == nil {
		t.Fatal("appended through a link")
	}
	list, _ := tr.List("")
	for _, e := range list {
		if e.Name == "out" || e.Name == "s" {
			t.Fatal("link listed")
		}
	}
	if _, err := os.Stat(filepath.Join(outside, "new")); err == nil {
		t.Fatal("file escaped")
	}
}

func TestDotDotAndReserved(t *testing.T) {
	tr, _ := newTree(t, fsys.PermWrite)
	for _, n := range []string{"../x", "a/../../x", ".fssd/tmp", ".FSSD"} {
		if _, err := tr.Stat(n); !errors.Is(err, fsys.ErrInvalidName) {
			t.Errorf("%q: %v", n, err)
		}
	}
	w, _ := tr.Create("f")
	writeAll(t, w, "x") // makes the reserved area
	list, _ := tr.List("")
	if len(list) != 1 || list[0].Name != "f" {
		t.Fatalf("listing %v", list)
	}
}

func TestRenameRules(t *testing.T) {
	tr, _ := newTree(t, fsys.PermWrite)
	_ = tr.MkdirAll("d/e")
	_ = tr.Mkdir("x")
	w, _ := tr.Create("f")
	writeAll(t, w, "1")
	w, _ = tr.Create("g")
	writeAll(t, w, "2")
	if err := tr.Rename("f", "g"); err != nil || readAll(t, tr, "g") != "1" {
		t.Fatalf("file over file: %v", err)
	}
	if err := tr.Rename("d", "x"); !errors.Is(err, fsys.ErrExists) {
		t.Fatalf("dir over dir: %v", err)
	}
	if err := tr.Rename("d", "d/e/inside"); !errors.Is(err, fsys.ErrInvalidName) {
		t.Fatalf("dir into itself: %v", err)
	}
	if err := tr.Rename("", "z"); !errors.Is(err, fsys.ErrInvalidName) {
		t.Fatalf("share root: %v", err)
	}
}

func TestRemove(t *testing.T) {
	tr, _ := newTree(t, fsys.PermWrite)
	_ = tr.MkdirAll("d/e")
	if err := tr.Remove("d"); !errors.Is(err, fsys.ErrNotEmpty) {
		t.Fatalf("non-empty: %v", err)
	}
	if err := tr.RemoveAll("d"); err != nil {
		t.Fatal(err)
	}
	if err := tr.Remove("d"); !errors.Is(err, fsys.ErrNotFound) {
		t.Fatalf("gone: %v", err)
	}
	if err := tr.RemoveAll(""); !errors.Is(err, fsys.ErrInvalidName) {
		t.Fatal("removed the share")
	}
}

func TestStageSurvivesAndCommits(t *testing.T) {
	tr, _ := newTree(t, fsys.PermWrite)
	s, err := tr.Stage("up1")
	if err != nil {
		t.Fatal(err)
	}
	_, _ = s.WriteAt([]byte("world"), 6)
	_ = s.Close()
	s, _ = tr.Stage("up1")
	_, _ = s.WriteAt([]byte("hello "), 0)
	if n, _ := s.Size(); n != 11 {
		t.Fatalf("size %d", n)
	}
	if err := s.Commit("out.txt"); err != nil {
		t.Fatal(err)
	}
	if readAll(t, tr, "out.txt") != "hello world" {
		t.Fatal("commit content")
	}
	if _, err := tr.Stage("../x"); !errors.Is(err, fsys.ErrInvalidName) {
		t.Fatal("bad key")
	}
}

func TestMkdirAndStat(t *testing.T) {
	tr, _ := newTree(t, fsys.PermWrite)
	if err := tr.Mkdir("a/b"); err == nil {
		t.Fatal("mkdir without parent")
	}
	if err := tr.MkdirAll("a/b"); err != nil {
		t.Fatal(err)
	}
	if err := tr.Mkdir("a"); !errors.Is(err, fsys.ErrExists) {
		t.Fatalf("exists: %v", err)
	}
	st, err := tr.Stat("a/b")
	if err != nil || !st.Dir || st.Name != "b" {
		t.Fatalf("stat %v %v", st, err)
	}
	if _, err := tr.Open("a"); !errors.Is(err, fsys.ErrIsDir) {
		t.Fatal("opened a dir")
	}
	if _, _, err := tr.Usage(); err != nil {
		t.Fatal(err)
	}
}

func TestNewRefusesMissing(t *testing.T) {
	if _, err := New(filepath.Join(t.TempDir(), "none"), fsys.PermRead); err == nil {
		t.Fatal("missing root accepted")
	}
}
