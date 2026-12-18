package openrc

import (
	"errors"
	"io/fs"
	"strings"
	"testing"
	"time"
)

// node is one path in memPaths.
type node struct {
	mode  fs.FileMode
	owner [2]int
	items int
}

// memPaths is an in-memory PathOps; parentUID is who owns every directory.
type memPaths struct {
	nodes     map[string]*node
	parentUID int
	euid      int
}

type memInfo struct{ n *node }

func (i memInfo) Name() string       { return "" }
func (i memInfo) Size() int64        { return 0 }
func (i memInfo) Mode() fs.FileMode  { return i.n.mode }
func (i memInfo) ModTime() time.Time { return time.Time{} }
func (i memInfo) IsDir() bool        { return i.n.mode.IsDir() }
func (i memInfo) Sys() any           { return nil }

func (m *memPaths) Lstat(p string) (fs.FileInfo, error) {
	if n := m.nodes[p]; n != nil {
		return memInfo{n}, nil
	}
	return nil, fs.ErrNotExist
}
func (m *memPaths) ParentOwner(string) (int, error) { return m.parentUID, nil }
func (m *memPaths) Mkdir(p string, mode fs.FileMode) error {
	m.nodes[p] = &node{mode: fs.ModeDir | mode}
	return nil
}
func (m *memPaths) CreateFile(p string, mode fs.FileMode, truncate bool) error {
	if n := m.nodes[p]; n != nil && !truncate {
		return fs.ErrExist
	}
	m.nodes[p] = &node{mode: mode}
	return nil
}
func (m *memPaths) Mkfifo(p string, mode fs.FileMode) error {
	m.nodes[p] = &node{mode: fs.ModeNamedPipe | mode}
	return nil
}
func (m *memPaths) EmptyDir(p string) error { m.nodes[p].items = 0; return nil }
func (m *memPaths) Chmod(p string, mode fs.FileMode) error {
	m.nodes[p].mode = m.nodes[p].mode.Type() | mode
	return nil
}
func (m *memPaths) Chown(p string, uid, gid int) error {
	m.nodes[p].owner = [2]int{uid, gid}
	return nil
}
func (m *memPaths) Owner(spec string) (int, int, error) {
	if spec == "www:www" {
		return 33, 33, nil
	}
	return 0, 0, errors.New("unknown user")
}
func (m *memPaths) Writable(p string) bool { return m.nodes[p] != nil }
func (m *memPaths) Euid() int              { return m.euid }

// runCheckpath runs checkpath through a script with the given paths.
func runCheckpath(t *testing.T, m *memPaths, args string) (string, int) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", "start() { checkpath "+args+"; }\n")
	var errOut strings.Builder
	code := Run(Config{Root: tr.root, Script: tr.root + "/etc/init.d/svc", Args: []string{"start"},
		Stdin: strings.NewReader(""), Stdout: &strings.Builder{}, Stderr: &errOut, Procs: tr.procs, FS: helperFS{},
		Signals: noSignals{}, Prober: okProber{}, Now: time.Now, Sleep: func(time.Duration) {}, State: tr.state, Paths: m})
	return errOut.String(), code
}

func TestCheckpathCreatesWithModeAndOwner(t *testing.T) {
	m := &memPaths{nodes: map[string]*node{}}
	if errOut, code := runCheckpath(t, m, "-d -m 0750 -o www:www /run/www; checkpath -f -m 0640 /run/www.lock"); code != 0 {
		t.Fatalf("%d %s", code, errOut)
	}
	d, f := m.nodes["/run/www"], m.nodes["/run/www.lock"]
	if d == nil || d.mode != fs.ModeDir|0o750 || d.owner != [2]int{33, 33} || f == nil || f.mode != 0o640 {
		t.Fatalf("dir %+v file %+v", d, f)
	}
}

func TestCheckpathRefusesSymlinksWrongTypesAndForeignParents(t *testing.T) {
	m := &memPaths{nodes: map[string]*node{"/run/link": {mode: fs.ModeSymlink}, "/run/file": {mode: 0o644}}}
	if errOut, code := runCheckpath(t, m, "-d /run/link"); code == 0 || !strings.Contains(errOut, "symbolic link") {
		t.Fatalf("symlink: %d %s", code, errOut)
	}
	if errOut, code := runCheckpath(t, m, "-d /run/file"); code == 0 || !strings.Contains(errOut, "not the kind") {
		t.Fatalf("wrong type: %d %s", code, errOut)
	}
	m.parentUID = 1000
	if errOut, code := runCheckpath(t, m, "-f -m 0600 /run/file"); code == 0 || !strings.Contains(errOut, "not owned by root") {
		t.Fatalf("foreign parent: %d %s", code, errOut)
	}
	if m.nodes["/run/file"].mode != 0o644 {
		t.Fatal("the mode changed under a foreign parent")
	}
	if errOut, code := runCheckpath(t, m, "-o nobody-q /run/x -f"); code == 0 || errOut == "" {
		t.Fatalf("bad usage accepted: %d", code)
	}
}

func TestCheckpathEmptiesTruncatesAndTests(t *testing.T) {
	m := &memPaths{nodes: map[string]*node{"/run/d": {mode: fs.ModeDir | 0o755, items: 3}}}
	if _, code := runCheckpath(t, m, "-D /run/d; checkpath -p /run/fifo"); code != 0 || m.nodes["/run/d"].items != 0 || m.nodes["/run/fifo"].mode&fs.ModeNamedPipe == 0 {
		t.Fatalf("code %d nodes %+v", code, m.nodes)
	}
	if _, code := runCheckpath(t, m, "-W /run/d"); code != 0 {
		t.Fatal("-W on a writable path")
	}
	if _, code := runCheckpath(t, m, "-W /run/none"); code == 0 {
		t.Fatal("-W on a missing path")
	}
	if _, code := runCheckpath(t, m, "-d -m 999 /run/x"); code == 0 {
		t.Fatal("bad mode accepted")
	}
}

func BenchmarkParseCheckpath(b *testing.B) {
	for b.Loop() {
		_, _ = parseCheckpath([]string{"-d", "-m", "0750", "-o", "www:www", "/run/www"})
	}
}
