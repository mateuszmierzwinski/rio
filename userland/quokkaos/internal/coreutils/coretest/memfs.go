// Package coretest is the commands' test bench: an in-memory file system
// (MemFS), a fake machine (Sys) and Run, which runs one Tool over them and
// returns what it printed. No test of a command touches the real disk.
package coretest

import (
	"bytes"
	"io"
	"io/fs"
	"os"
	"path"
	"sort"
	"strings"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// node is one file, directory or symbolic link.
type node struct {
	mode   fs.FileMode
	data   []byte
	target string // a link's
	mtime  time.Time
	meta   coreutils.FileMeta
}

// MemFS is a file system in memory, rooted at "/", working directory Cwd.
// Owners default to root; Now stamps new files and changes.
type MemFS struct {
	nodes   map[string]*node
	Cwd     string
	Now     time.Time
	nextIno uint64
	Free    uint64 // what Statfs reports as available
}

// NewMemFS is an empty file system holding only "/", with /tmp.
func NewMemFS() *MemFS {
	m := &MemFS{nodes: map[string]*node{}, Cwd: "/", Now: time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC), Free: 1 << 30}
	m.add("/", &node{mode: fs.ModeDir | 0o755})
	m.add("/tmp", &node{mode: fs.ModeDir | 0o1777})
	return m
}

// add stores n at p with a fresh inode number.
func (m *MemFS) add(p string, n *node) {
	m.nextIno++
	n.meta.Ino, n.meta.Nlink = m.nextIno, 1
	if n.mtime.IsZero() {
		n.mtime = m.Now
	}
	n.meta.Atime, n.meta.Ctime = n.mtime, n.mtime
	m.nodes[p] = n
}

// WriteFile makes a file (and its directories) holding text: a fixture.
func (m *MemFS) WriteFile(p, text string, perm fs.FileMode) {
	p = m.abs(p)
	m.MkdirAll(path.Dir(p))
	m.add(p, &node{mode: perm, data: []byte(text)})
}

// MkdirAll makes a directory and its parents: a fixture.
func (m *MemFS) MkdirAll(p string) {
	p = m.abs(p)
	if p == "/" || m.nodes[p] != nil {
		return
	}
	m.MkdirAll(path.Dir(p))
	m.add(p, &node{mode: fs.ModeDir | 0o755})
}

// Content is a file's text, "" when it is missing: for assertions.
func (m *MemFS) Content(p string) string {
	if n := m.nodes[m.abs(p)]; n != nil {
		return string(n.data)
	}
	return ""
}

// Exists is whether anything is at p (not following a link).
func (m *MemFS) Exists(p string) bool { return m.nodes[m.abs(p)] != nil }

// abs is p made absolute against Cwd and cleaned.
func (m *MemFS) abs(p string) string {
	if !strings.HasPrefix(p, "/") {
		p = path.Join(m.Cwd, p)
	}
	return path.Clean(p)
}

// resolve is p with every symbolic link followed (the last one too when
// follow is set); ELOOP past eight.
func (m *MemFS) resolve(p string, follow bool) (string, error) {
	p = m.abs(p)
	for hops := 0; hops < 8; hops++ {
		dir, err := m.resolveDir(path.Dir(p), hops)
		if err != nil {
			return "", err
		}
		p = path.Join(dir, path.Base(p))
		n := m.nodes[p]
		if n == nil || n.mode&fs.ModeSymlink == 0 || !follow || p == "/" {
			return p, nil
		}
		p = m.linkTarget(p, n)
	}
	return "", syscall.ELOOP
}

// resolveDir is a parent path with its links followed.
func (m *MemFS) resolveDir(dir string, hops int) (string, error) {
	if dir == "/" || hops > 8 {
		return dir, nil
	}
	return m.resolve(dir, true)
}

// linkTarget is where the link at p points, absolute.
func (m *MemFS) linkTarget(p string, n *node) string {
	if strings.HasPrefix(n.target, "/") {
		return path.Clean(n.target)
	}
	return path.Join(path.Dir(p), n.target)
}

// lookup is the node at p, following links as asked.
func (m *MemFS) lookup(op, p string, follow bool) (string, *node, error) {
	rp, err := m.resolve(p, follow)
	if err != nil {
		return "", nil, &fs.PathError{Op: op, Path: p, Err: err}
	}
	n := m.nodes[rp]
	if n == nil {
		return rp, nil, &fs.PathError{Op: op, Path: p, Err: syscall.ENOENT}
	}
	return rp, n, nil
}

// parentDir checks that p's directory exists and is one.
func (m *MemFS) parentDir(op, p string) (string, error) {
	rp, err := m.resolve(p, false)
	if err != nil {
		return "", &fs.PathError{Op: op, Path: p, Err: err}
	}
	if d := m.nodes[path.Dir(rp)]; d == nil || !d.mode.IsDir() {
		return "", &fs.PathError{Op: op, Path: p, Err: syscall.ENOENT}
	}
	return rp, nil
}

// children are the names directly inside dir, sorted.
func (m *MemFS) children(dir string) []string {
	var out []string
	for p := range m.nodes {
		if p != "/" && path.Dir(p) == dir {
			out = append(out, path.Base(p))
		}
	}
	sort.Strings(out)
	return out
}

// info is n as an fs.FileInfo named name.
func (m *MemFS) info(name string, n *node) fs.FileInfo {
	return fileInfo{name: name, n: n}
}

// fileInfo is fs.FileInfo over a node.
type fileInfo struct {
	name string
	n    *node
}

func (f fileInfo) Name() string { return f.name }
func (f fileInfo) Size() int64 {
	if f.n.mode&fs.ModeSymlink != 0 {
		return int64(len(f.n.target))
	}
	return int64(len(f.n.data))
}
func (f fileInfo) Mode() fs.FileMode  { return f.n.mode }
func (f fileInfo) ModTime() time.Time { return f.n.mtime }
func (f fileInfo) IsDir() bool        { return f.n.mode.IsDir() }
func (f fileInfo) Sys() any {
	meta := f.n.meta
	meta.Blocks = (f.Size() + 511) / 512
	return &meta
}

// handle is an open file: reads from a snapshot, writes into the node.
type handle struct {
	n     *node
	r     *bytes.Reader
	write bool
	dir   bool // a directory: reading it is EISDIR, as read(2) answers
	pos   int  // where the next write lands, unless the file is O_APPEND
	appnd bool
	fs    *MemFS
}

// Read reads the file's contents; a directory answers EISDIR.
func (h *handle) Read(p []byte) (int, error) {
	if h.dir {
		return 0, syscall.EISDIR
	}
	if h.r == nil {
		return 0, syscall.EBADF
	}
	return h.r.Read(p)
}

// Write writes p at the handle's position (the end with O_APPEND),
// building new contents so that p is never written into.
func (h *handle) Write(p []byte) (int, error) {
	if !h.write {
		return 0, syscall.EBADF
	}
	if h.appnd || h.pos > len(h.n.data) {
		h.pos = len(h.n.data)
	}
	tail := h.n.data[min(h.pos+len(p), len(h.n.data)):]
	data := make([]byte, 0, h.pos+len(p)+len(tail))
	data = append(append(append(data, h.n.data[:h.pos]...), p...), tail...)
	h.n.data = data
	h.pos += len(p)
	h.n.mtime = h.fs.Now
	return len(p), nil
}

// Close does nothing: a MemFS file holds no resource.
func (h *handle) Close() error { return nil }

var _ io.ReadWriteCloser = (*handle)(nil)

// isWrite is whether flags open for writing.
func isWrite(flag int) bool { return flag&(os.O_WRONLY|os.O_RDWR) != 0 }
