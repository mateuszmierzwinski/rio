package s3

import (
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// listTree is a localfs Tree holding files (and "dir/" empty folders).
func listTree(t testing.TB, names ...string) fsys.Tree {
	t.Helper()
	dir := t.TempDir()
	for _, n := range names {
		p := filepath.Join(dir, n)
		if strings.HasSuffix(n, "/") {
			_ = os.MkdirAll(p, 0o755)
			continue
		}
		_ = os.MkdirAll(filepath.Dir(p), 0o755)
		_ = os.WriteFile(p, []byte(n), 0o644)
	}
	tr, err := localfs.New(dir, fsys.PermWrite)
	if err != nil {
		t.Fatal(err)
	}
	return tr
}

func resultKeys(r listResult) string {
	var out []string
	for _, o := range r.objects {
		out = append(out, o.key)
	}
	for _, p := range r.prefixes {
		out = append(out, p+"(p)")
	}
	return strings.Join(out, ",")
}

func TestWalkerKeyOrder(t *testing.T) {
	tr := listTree(t, "a", "a.txt", "a0", "b/c", "a-/x")
	tr2 := listTree(t, "a/b", "a.txt", "a0")
	r, err := listObjects(tr, listQuery{maxKeys: 1000}, 100)
	if err != nil || resultKeys(r) != "a,a-/x,a.txt,a0,b/c" {
		t.Fatalf("order %s %v", resultKeys(r), err)
	}
	r, _ = listObjects(tr2, listQuery{maxKeys: 1000}, 100)
	if resultKeys(r) != "a.txt,a/b,a0" {
		t.Fatalf("dir key order %s", resultKeys(r))
	}
}

func TestWalkerFolderMarkers(t *testing.T) {
	tr := listTree(t, "e/", "f/g/", "f/h.txt")
	r, _ := listObjects(tr, listQuery{maxKeys: 1000}, 100)
	if resultKeys(r) != "e/,f/g/,f/h.txt" {
		t.Fatalf("markers %s", resultKeys(r))
	}
	r, _ = listObjects(tr, listQuery{maxKeys: 1000, delimiter: "/"}, 100)
	if resultKeys(r) != "e/(p),f/(p)" {
		t.Fatalf("delimited markers %s", resultKeys(r))
	}
}

func TestWalkerPrefixInsideName(t *testing.T) {
	tr := listTree(t, "ab/c", "abc", "ax", "b")
	r, _ := listObjects(tr, listQuery{prefix: "ab", maxKeys: 1000}, 100)
	if resultKeys(r) != "ab/c,abc" {
		t.Fatalf("prefix ab %s", resultKeys(r))
	}
	r, _ = listObjects(tr, listQuery{prefix: "zz/", maxKeys: 1000}, 100)
	if resultKeys(r) != "" || r.truncated {
		t.Fatalf("missing prefix dir %s", resultKeys(r))
	}
	r, _ = listObjects(tr, listQuery{prefix: "../", maxKeys: 1000}, 100)
	if resultKeys(r) != "" {
		t.Fatalf("traversal prefix %s", resultKeys(r))
	}
}

func TestWalkerCustomDelimiter(t *testing.T) {
	tr := listTree(t, "x-1", "x-2", "y-1/z", "y")
	r, _ := listObjects(tr, listQuery{delimiter: "-", maxKeys: 1000}, 100)
	if resultKeys(r) != "y,x-(p),y-(p)" {
		t.Fatalf("custom delimiter %s", resultKeys(r))
	}
}

func TestWalkerLimitAlwaysProgresses(t *testing.T) {
	names := []string{"d/e/f/1", "d/e/f/2", "d/e/g", "d/h", "i"}
	tr := listTree(t, names...)
	var all []string
	q := listQuery{maxKeys: 1000}
	for range 20 {
		r, err := listObjects(tr, q, 1)
		if err != nil {
			t.Fatal(err)
		}
		if k := resultKeys(r); k != "" {
			all = append(all, k)
		}
		if !r.truncated {
			break
		}
		q.marker = r.next
	}
	if strings.Join(all, ",") != strings.Join(names, ",") {
		t.Fatalf("walk limit 1: %v", all)
	}
}

func BenchmarkListObjects(b *testing.B) {
	var names []string
	for i := range 300 {
		names = append(names, "dir"+string(rune('a'+i%10))+"/f"+strings.Repeat("x", i%13))
	}
	tr := listTree(b, names...)
	for b.Loop() {
		_, _ = listObjects(tr, listQuery{maxKeys: 1000, delimiter: "/"}, 100000)
	}
}
