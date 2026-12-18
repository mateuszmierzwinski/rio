package coretest

import (
	"bytes"
	"io"
	"io/fs"
	"os"
	"path"
	"strings"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Open opens for reading.
func (m *MemFS) Open(name string) (io.ReadCloser, error) {
	return m.OpenFile(name, os.O_RDONLY, 0)
}

// OpenFile opens with os's flags: O_CREATE, O_EXCL, O_TRUNC, O_APPEND.
func (m *MemFS) OpenFile(name string, flag int, perm fs.FileMode) (io.ReadWriteCloser, error) {
	if flag&(os.O_CREATE|os.O_EXCL) == os.O_CREATE|os.O_EXCL && m.Exists(name) {
		return nil, &fs.PathError{Op: "open", Path: name, Err: syscall.EEXIST} // even a dangling link, as Linux
	}
	_, n, err := m.lookup("open", name, true)
	if err != nil && flag&os.O_CREATE != 0 {
		return m.create(name, perm)
	}
	if err != nil {
		return nil, err
	}
	if flag&(os.O_CREATE|os.O_EXCL) == os.O_CREATE|os.O_EXCL {
		return nil, &fs.PathError{Op: "open", Path: name, Err: syscall.EEXIST}
	}
	if n.mode.IsDir() && isWrite(flag) {
		return nil, &fs.PathError{Op: "open", Path: name, Err: syscall.EISDIR}
	}
	if flag&os.O_TRUNC != 0 && isWrite(flag) {
		n.data = nil
	}
	return m.handleOf(n, flag), nil
}

// handleOf is an open handle on n.
func (m *MemFS) handleOf(n *node, flag int) *handle {
	h := &handle{n: n, write: isWrite(flag), appnd: flag&os.O_APPEND != 0, fs: m}
	if !n.mode.IsDir() && flag&os.O_WRONLY == 0 {
		h.r = bytes.NewReader(append([]byte(nil), n.data...))
	}
	h.dir = n.mode.IsDir()
	return h
}

// create makes an empty file at name.
func (m *MemFS) create(name string, perm fs.FileMode) (io.ReadWriteCloser, error) {
	rp, err := m.parentDir("open", name)
	if err != nil {
		return nil, err
	}
	n := &node{mode: perm.Perm()}
	m.add(rp, n)
	return &handle{n: n, write: true, fs: m}, nil
}

// Stat follows links.
func (m *MemFS) Stat(name string) (fs.FileInfo, error) {
	rp, n, err := m.lookup("stat", name, true)
	if err != nil {
		return nil, err
	}
	return m.info(path.Base(rp), n), nil
}

// Lstat does not follow a link at name.
func (m *MemFS) Lstat(name string) (fs.FileInfo, error) {
	rp, n, err := m.lookup("lstat", name, false)
	if err != nil {
		return nil, err
	}
	return m.info(path.Base(rp), n), nil
}

// ReadDir lists a directory, sorted by name.
func (m *MemFS) ReadDir(name string) ([]fs.DirEntry, error) {
	rp, n, err := m.lookup("open", name, true)
	if err != nil {
		return nil, err
	}
	if !n.mode.IsDir() {
		return nil, &fs.PathError{Op: "readdirent", Path: name, Err: syscall.ENOTDIR}
	}
	var out []fs.DirEntry
	for _, c := range m.children(rp) {
		out = append(out, fs.FileInfoToDirEntry(m.info(c, m.nodes[path.Join(rp, c)])))
	}
	return out, nil
}

// Mkdir makes one directory.
func (m *MemFS) Mkdir(name string, perm fs.FileMode) error {
	rp, err := m.parentDir("mkdir", name)
	if err != nil {
		return err
	}
	if m.nodes[rp] != nil {
		return &fs.PathError{Op: "mkdir", Path: name, Err: syscall.EEXIST}
	}
	m.add(rp, &node{mode: fs.ModeDir | perm.Perm()})
	return nil
}

// Remove removes a file, a link or an empty directory.
func (m *MemFS) Remove(name string) error {
	rp, n, err := m.lookup("remove", name, false)
	if err != nil {
		return err
	}
	if n.mode.IsDir() && len(m.children(rp)) > 0 {
		return &fs.PathError{Op: "remove", Path: name, Err: syscall.ENOTEMPTY}
	}
	delete(m.nodes, rp)
	return nil
}

// Rename moves a node and everything below it.
func (m *MemFS) Rename(oldpath, newpath string) error {
	from, n, err := m.lookup("rename", oldpath, false)
	if err != nil {
		return err
	}
	to, err := m.parentDir("rename", newpath)
	if err != nil {
		return err
	}
	if t := m.nodes[to]; t != nil && t.mode.IsDir() && len(m.children(to)) > 0 {
		return &os.LinkError{Op: "rename", Old: oldpath, New: newpath, Err: syscall.ENOTEMPTY}
	}
	for p, c := range m.nodes {
		if strings.HasPrefix(p, from+"/") {
			delete(m.nodes, p)
			m.nodes[to+strings.TrimPrefix(p, from)] = c
		}
	}
	delete(m.nodes, from)
	m.nodes[to] = n
	return nil
}

// Symlink makes name a link to target.
func (m *MemFS) Symlink(target, name string) error {
	rp, err := m.parentDir("symlink", name)
	if err != nil {
		return err
	}
	if m.nodes[rp] != nil {
		return &os.LinkError{Op: "symlink", Old: target, New: name, Err: syscall.EEXIST}
	}
	m.add(rp, &node{mode: fs.ModeSymlink | 0o777, target: target})
	return nil
}

// Link makes newpath another name for oldpath's file.
func (m *MemFS) Link(oldpath, newpath string) error {
	_, n, err := m.lookup("link", oldpath, false)
	if err != nil {
		return err
	}
	rp, err := m.parentDir("link", newpath)
	if err != nil {
		return err
	}
	if m.nodes[rp] != nil {
		return &os.LinkError{Op: "link", Old: oldpath, New: newpath, Err: syscall.EEXIST}
	}
	n.meta.Nlink++
	m.nodes[rp] = n
	return nil
}

// Readlink is a link's target.
func (m *MemFS) Readlink(name string) (string, error) {
	_, n, err := m.lookup("readlink", name, false)
	if err != nil {
		return "", err
	}
	if n.mode&fs.ModeSymlink == 0 {
		return "", &fs.PathError{Op: "readlink", Path: name, Err: syscall.EINVAL}
	}
	return n.target, nil
}

// Chmod changes the permission bits (and setuid, setgid, sticky).
func (m *MemFS) Chmod(name string, mode fs.FileMode) error {
	_, n, err := m.lookup("chmod", name, true)
	if err != nil {
		return err
	}
	n.mode = n.mode.Type() | mode&(fs.ModePerm|fs.ModeSetuid|fs.ModeSetgid|fs.ModeSticky)
	return nil
}

// Chown changes the owner of what name points to; -1 keeps a value.
func (m *MemFS) Chown(name string, uid, gid int) error { return m.chown("chown", name, uid, gid, true) }

// Lchown changes the owner of a link itself.
func (m *MemFS) Lchown(name string, uid, gid int) error {
	return m.chown("lchown", name, uid, gid, false)
}

func (m *MemFS) chown(op, name string, uid, gid int, follow bool) error {
	_, n, err := m.lookup(op, name, follow)
	if err != nil {
		return err
	}
	if uid >= 0 {
		n.meta.UID = uid
	}
	if gid >= 0 {
		n.meta.GID = gid
	}
	return nil
}

// Chtimes sets the access and modification times.
func (m *MemFS) Chtimes(name string, atime, mtime time.Time) error {
	_, n, err := m.lookup("chtimes", name, true)
	if err != nil {
		return err
	}
	n.meta.Atime, n.mtime = atime, mtime
	return nil
}

// Getwd is Cwd.
func (m *MemFS) Getwd() (string, error) { return m.Cwd, nil }

// Statfs reports a 2 GiB file system with Free bytes available.
func (m *MemFS) Statfs(string) (coreutils.FSStats, error) {
	return coreutils.FSStats{Total: 2 << 30, Free: m.Free, Avail: m.Free, Files: 1000, FilesFree: 900, BlockSize: 4096}, nil
}

var _ coreutils.FS = (*MemFS)(nil)
