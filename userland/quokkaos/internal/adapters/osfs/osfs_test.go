package osfs

import (
	"os"
	"path/filepath"
	"testing"
)

// fill makes a file, a directory with a file and a link to outside in dir.
func fill(t testing.TB, dir, outside string) {
	t.Helper()
	if err := os.WriteFile(filepath.Join(dir, "a.pid"), []byte("1"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.MkdirAll(filepath.Join(dir, "openrc", "started"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "openrc", "started", "sshd"), nil, 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(dir, "link")); err != nil {
		t.Fatal(err)
	}
}

func TestEmptyDirRemovesEverythingButFollowsNoLink(t *testing.T) {
	dir, outside := t.TempDir(), t.TempDir()
	keep := filepath.Join(outside, "keep")
	if err := os.WriteFile(keep, []byte("x"), 0o600); err != nil {
		t.Fatal(err)
	}
	fill(t, dir, outside)
	if err := (Files{}).EmptyDir(dir); err != nil {
		t.Fatalf("EmptyDir: %v", err)
	}
	if left, _ := os.ReadDir(dir); len(left) != 0 {
		t.Fatalf("left %d entries", len(left))
	}
	if _, err := os.Stat(keep); err != nil {
		t.Fatalf("a link's target was touched: %v", err)
	}
	if fi, err := os.Stat(dir); err != nil || !fi.IsDir() {
		t.Fatal("the directory itself must stay")
	}
}

func TestEmptyDirOfAMissingDirectoryIsDone(t *testing.T) {
	if err := (Files{}).EmptyDir(filepath.Join(t.TempDir(), "absent")); err != nil {
		t.Fatalf("missing dir: %v", err)
	}
}

func TestEmptyDirRefusesRootEmptyAndRelative(t *testing.T) {
	for _, dir := range []string{"/", "", "run", "./run", "/..", "//"} {
		if err := (Files{}).EmptyDir(dir); err != errNotEmptiable {
			t.Errorf("EmptyDir(%q) = %v, want refusal", dir, err)
		}
	}
}

func BenchmarkEmptyDir(b *testing.B) {
	outside := b.TempDir()
	for b.Loop() {
		dir := b.TempDir()
		fill(b, dir, outside)
		if err := (Files{}).EmptyDir(dir); err != nil {
			b.Fatal(err)
		}
	}
}

func BenchmarkEmptiable(b *testing.B) {
	for b.Loop() {
		_ = emptiable("/run")
	}
}
