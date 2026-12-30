// SPDX-License-Identifier: MIT

package installfs

import (
	"crypto/sha256"
	"errors"
	"io"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

func install(t *testing.T, files client.Files, name, body string) {
	t.Helper()
	staged, err := files.Stage(name)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = staged.Discard() }()
	if _, err := io.WriteString(staged, body); err != nil {
		t.Fatal(err)
	}
	if err := staged.Commit(); err != nil {
		t.Fatal(err)
	}
}

func content(t *testing.T, path string) string {
	t.Helper()
	text, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return string(text)
}

func names(t *testing.T, dir string) []string {
	t.Helper()
	entries, err := os.ReadDir(dir)
	if err != nil {
		t.Fatal(err)
	}
	var found []string
	for _, entry := range entries {
		found = append(found, entry.Name())
	}
	return found
}

func TestInstallThenReplaceKeepsThePrevious(t *testing.T) {
	root := t.TempDir()
	files := Programs(root)
	install(t, files, "editor", "first")
	info, err := os.Stat(filepath.Join(root, "editor"))
	if err != nil || info.Mode().Perm() != 0o755 {
		t.Fatalf("mode %v, %v", info.Mode(), err)
	}
	install(t, files, "editor", "second")
	install(t, files, "editor", "third")
	if content(t, filepath.Join(root, "editor")) != "third" || content(t, filepath.Join(root, "editor.prev")) != "second" {
		t.Fatal("the program or its previous version is not what was installed")
	}
	if got := names(t, root); len(got) != 2 {
		t.Fatalf("left behind: %v", got)
	}
}

func TestDiscardLeavesTheOldProgram(t *testing.T) {
	root := t.TempDir()
	files := Programs(root)
	install(t, files, "editor", "first")
	staged, err := files.Stage("editor")
	if err != nil {
		t.Fatal(err)
	}
	_, _ = io.WriteString(staged, "half a download")
	if err := staged.Discard(); err != nil {
		t.Fatal(err)
	}
	if content(t, filepath.Join(root, "editor")) != "first" || len(names(t, root)) != 1 {
		t.Fatalf("after a discard: %v", names(t, root))
	}
}

func TestStageRefusesNamesThatArePaths(t *testing.T) {
	root := t.TempDir()
	files := Programs(filepath.Join(root, "bin"))
	if err := os.Mkdir(filepath.Join(root, "bin"), 0o755); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"../escape", "/etc/passwd", "a/b", "", "a\x00b", ".hidden"} {
		if _, err := files.Stage(name); !errors.Is(err, manifest.ErrName) {
			t.Errorf("Stage(%q): got %v", name, err)
		}
		if _, _, err := files.Digest(name); !errors.Is(err, manifest.ErrName) {
			t.Errorf("Digest(%q): got %v", name, err)
		}
	}
	if got := names(t, root); len(got) != 1 {
		t.Fatalf("something was written outside the install directory: %v", got)
	}
}

func TestStageFailsWithoutAnInstallDirectory(t *testing.T) {
	if _, err := Programs(filepath.Join(t.TempDir(), "absent")).Stage("editor"); err == nil {
		t.Fatal("staged into a directory that does not exist")
	}
}

func TestDigest(t *testing.T) {
	files := Programs(t.TempDir())
	install(t, files, "editor", "the editor")
	n, sum, err := files.Digest("editor")
	want := sha256.Sum256([]byte("the editor"))
	if err != nil || n != 10 || string(sum) != string(want[:]) {
		t.Fatalf("got %d, %x, %v", n, sum, err)
	}
	if _, _, err := files.Digest("shell"); err == nil {
		t.Fatal("a missing program has a digest")
	}
}

func TestCopyFile(t *testing.T) {
	dir := t.TempDir()
	from, to := filepath.Join(dir, "from"), filepath.Join(dir, "to")
	if err := os.WriteFile(from, []byte("program"), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := copyFile(from, to); err != nil || content(t, to) != "program" {
		t.Fatalf("copy: %v", err)
	}
	if err := copyFile(from, to); err == nil {
		t.Fatal("copied over an existing file")
	}
	if err := copyFile(filepath.Join(dir, "absent"), filepath.Join(dir, "x")); err == nil {
		t.Fatal("copied a file that does not exist")
	}
}
