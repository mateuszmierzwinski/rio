// SPDX-License-Identifier: MIT

package files

import (
	"errors"
	"os"
	"path/filepath"
	"slices"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/planview/internal/review"
)

// repository makes one with a few files, some of which must never be shown.
func repository(t *testing.T) string {
	t.Helper()
	root := t.TempDir()
	for name, text := range map[string]string{
		"docs/a.md": "a", "docs/plan/devplan.csv": "x", "docs/.hidden.md": "h", "docs/run.sh": "s", "kernel/docs/k.md": "k",
		"binnacletoken.txt": "secret", "kernel/src/x.c": "c", "refs/r.txt": "r", "patches/p.patch": "p",
	} {
		path := filepath.Join(root, name)
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, []byte(text), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	return root
}

func TestReadOnlyWhatMayBeShown(t *testing.T) {
	root := repository(t)
	outside := filepath.Join(t.TempDir(), "o.md")
	if err := os.WriteFile(outside, []byte("out"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(outside, filepath.Join(root, "docs/link.md")); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink("../binnacletoken.txt", filepath.Join(root, "docs/token.txt")); err != nil {
		t.Fatal(err)
	}
	d := NewDocuments(root)
	for name, want := range map[string]string{"docs/a.md": "a", "refs/r.txt": "r", "kernel/docs/k.md": "k", "patches/p.patch": "p"} {
		if got, err := d.Read(name); err != nil || string(got) != want {
			t.Errorf("%s = %q, %v", name, got, err)
		}
	}
	for _, name := range []string{
		"", ".", "docs", "docs/", "docs/none.md", "docs/.hidden.md", "docs/run.sh", "binnacletoken.txt", "kernel/src/x.c",
		"docs/../binnacletoken.txt", "../x.md", "/etc/passwd", "docs//a.md", "./docs/a.md", "docs/link.md", "docs/a.md\x00", `docs\a.md`,
	} {
		if got, err := d.Read(name); !errors.Is(err, review.ErrNoDocument) {
			t.Errorf("%q = %q, %v", name, got, err)
		}
	}
	// A link that stays inside the repository still must not reach what the panel does not show.
	if got, err := d.Read("docs/token.txt"); err == nil {
		t.Errorf("a link to a token was followed: %q", got)
	}
}

func TestReadTooLarge(t *testing.T) {
	root := repository(t)
	if err := os.Truncate(filepath.Join(root, "docs/a.md"), maxDocument+1); err != nil {
		t.Fatal(err)
	}
	if _, err := NewDocuments(root).Read("docs/a.md"); !errors.Is(err, review.ErrNoDocument) {
		t.Errorf("err = %v", err)
	}
}

func TestAddNeverReplaces(t *testing.T) {
	root := repository(t)
	d := NewDocuments(root)
	for i, want := range []string{"n.md", "n-2.md", "n-3.md"} {
		got, err := d.Add("K2.1", "n.MD", []byte{byte('a' + i)})
		if err != nil || got != "docs/plan/attachments/K2.1/"+want {
			t.Fatalf("got %q, %v", got, err)
		}
	}
	if data, err := d.Read("docs/plan/attachments/K2.1/n.md"); err != nil || string(data) != "a" {
		t.Errorf("the first is now %q, %v", data, err)
	}
	for _, c := range []struct{ row, name string }{
		{"K2.1", "x.sh"}, {"K2.1", "x.html"}, {"K2.1", "x.svg"}, {"K2.1", "../x.md"}, {"K2.1", ".md"}, {"K2.1", "a b.md"}, {"K2.1", ""},
		{"../..", "x.md"}, {"", "x.md"}, {"a/b", "x.md"},
	} {
		if got, err := d.Add(c.row, c.name, []byte("x")); err == nil {
			t.Errorf("%+v was stored as %q", c, got)
		}
	}
	if _, err := d.Add("K2.1", "empty.md", nil); err == nil {
		t.Error("an empty file was stored")
	}
}

func TestList(t *testing.T) {
	got, err := NewDocuments(repository(t)).List()
	want := []string{"docs/a.md", "docs/plan/devplan.csv", "kernel/docs/k.md", "patches/p.patch"}
	if err != nil || !slices.Equal(got, want) {
		t.Errorf("got %q, %v", got, err)
	}
}

func TestLogFromManyWriters(t *testing.T) {
	root := repository(t)
	if got, err := NewLog(root).Read(); err != nil || len(got) != 0 {
		t.Fatalf("no log yet: %v, %v", got, err)
	}
	const writers, each = 8, 25
	var wg sync.WaitGroup
	for range writers {
		wg.Go(func() {
			l := NewLog(root)
			for range each {
				if err := l.Append(review.Entry{Time: time.Now(), Row: "K2.1", Event: review.EventComment, By: "matt", Text: "a\nb"}); err != nil {
					t.Error(err)
				}
			}
		})
	}
	wg.Wait()
	if got, err := NewLog(root).Read(); err != nil || len(got) != writers*each {
		t.Errorf("%d entries, %v", len(got), err)
	}
}
