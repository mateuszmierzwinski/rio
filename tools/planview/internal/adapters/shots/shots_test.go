// SPDX-License-Identifier: MIT

package shots

import (
	"os"
	"path/filepath"
	"testing"
	"time"
)

func write(t *testing.T, root, name string, at time.Time) {
	t.Helper()
	p := filepath.Join(root, "refs", "ui", name)
	if err := os.WriteFile(p, []byte("x"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Chtimes(p, at, at); err != nil {
		t.Fatal(err)
	}
}

func tree(t *testing.T) string {
	t.Helper()
	root := t.TempDir()
	if err := os.MkdirAll(filepath.Join(root, "refs", "ui"), 0o700); err != nil {
		t.Fatal(err)
	}
	return root
}

func TestNewestPicturesFirst(t *testing.T) {
	root := tree(t)
	base := time.Date(2026, 12, 22, 10, 0, 0, 0, time.UTC)
	write(t, root, "old.png", base)
	write(t, root, "new.jpg", base.Add(time.Hour))
	write(t, root, "b-same.png", base.Add(30*time.Minute))
	write(t, root, "a-same.PNG", base.Add(30*time.Minute))
	write(t, root, "notes.txt", base.Add(2*time.Hour))
	f, err := New(root, "refs/ui")
	if err != nil {
		t.Fatal(err)
	}
	got, err := f.Latest(3)
	if err != nil {
		t.Fatal(err)
	}
	want := []string{"refs/ui/new.jpg", "refs/ui/b-same.png", "refs/ui/a-same.PNG"}
	if len(got) != len(want) {
		t.Fatalf("got %d shots, want %d", len(got), len(want))
	}
	for i := range want {
		if got[i].Path != want[i] {
			t.Errorf("shot %d is %s, want %s", i, got[i].Path, want[i])
		}
	}
}

func TestLinksAndDirectoriesAreNotPictures(t *testing.T) {
	root := tree(t)
	outside := filepath.Join(t.TempDir(), "secret.png")
	if err := os.WriteFile(outside, []byte("x"), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(root, "refs", "ui", "link.png")); err != nil {
		t.Fatal(err)
	}
	if err := os.Mkdir(filepath.Join(root, "refs", "ui", "dir.png"), 0o700); err != nil {
		t.Fatal(err)
	}
	f, _ := New(root, "refs/ui")
	if got, err := f.Latest(10); err != nil || len(got) != 0 {
		t.Errorf("got %v, %v; want nothing", got, err)
	}
}

func TestOnlyUnderRefs(t *testing.T) {
	for _, dir := range []string{"docs", "refs/../kernel", "/etc", "refsx/ui", "../refs/ui"} {
		if _, err := New(t.TempDir(), dir); err != ErrOutside {
			t.Errorf("%q: %v, want ErrOutside", dir, err)
		}
	}
}

func TestNoDirectoryHasNoShots(t *testing.T) {
	f, _ := New(t.TempDir(), "refs/ui")
	if got, err := f.Latest(5); err != nil || got != nil {
		t.Errorf("got %v, %v", got, err)
	}
}

func BenchmarkLatest(b *testing.B) {
	root := b.TempDir()
	_ = os.MkdirAll(filepath.Join(root, "refs", "ui"), 0o700)
	for i := 0; i < 50; i++ {
		_ = os.WriteFile(filepath.Join(root, "refs", "ui", time.Unix(int64(i), 0).Format("150405")+".png"), []byte("x"), 0o600)
	}
	f, _ := New(root, "refs/ui")
	for b.Loop() {
		_, _ = f.Latest(8)
	}
}
