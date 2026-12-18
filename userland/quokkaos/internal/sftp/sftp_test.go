package sftp

import (
	"bytes"
	"encoding/binary"
	"errors"
	"io"
	"io/fs"
	"os"
	"sort"
	"strings"
	"testing"
	"time"
)

// memInfo is a file's information in the in-memory file system.
type memInfo struct {
	name string
	size int64
	mode fs.FileMode
}

func (i memInfo) Name() string       { return i.name }
func (i memInfo) Size() int64        { return i.size }
func (i memInfo) Mode() fs.FileMode  { return i.mode }
func (i memInfo) ModTime() time.Time { return time.Unix(1700000000, 0) }
func (i memInfo) IsDir() bool        { return i.mode.IsDir() }
func (i memInfo) Sys() any           { return nil }

// memFS is an in-memory FileSystem (no disk in unit tests, Rule 18).
type memFS struct {
	files map[string][]byte
	dirs  map[string]bool
}

func newMemFS() *memFS {
	return &memFS{files: map[string][]byte{}, dirs: map[string]bool{"/": true, "/root": true}}
}

// memFile is an open in-memory file.
type memFile struct {
	fs   *memFS
	path string
}

func (f *memFile) ReadAt(p []byte, off int64) (int, error) {
	data := f.fs.files[f.path]
	if off >= int64(len(data)) {
		return 0, io.EOF
	}
	n := copy(p, data[off:])
	if n < len(p) {
		return n, io.EOF
	}
	return n, nil
}

func (f *memFile) WriteAt(p []byte, off int64) (int, error) {
	data := f.fs.files[f.path]
	if need := off + int64(len(p)); need > int64(len(data)) {
		data = append(data, make([]byte, need-int64(len(data)))...)
	}
	copy(data[off:], p)
	f.fs.files[f.path] = data
	return len(p), nil
}

func (f *memFile) Close() error                      { return nil }
func (f *memFile) Stat() (fs.FileInfo, error)        { return f.fs.Stat(f.path) }
func (f *memFile) Sync() error                       { return nil }
func (f *memFile) Truncate(size int64) error         { return f.fs.Truncate(f.path, size) }
func (f *memFile) Chmod(fs.FileMode) error           { return nil }
func (m *memFS) Lstat(p string) (fs.FileInfo, error) { return m.Stat(p) }

func (m *memFS) OpenFile(p string, flag int, _ fs.FileMode) (File, error) {
	if _, ok := m.files[p]; !ok {
		if flag&os.O_CREATE == 0 {
			return nil, fs.ErrNotExist
		}
		m.files[p] = nil
	}
	if flag&os.O_TRUNC != 0 {
		m.files[p] = nil
	}
	return &memFile{fs: m, path: p}, nil
}

func (m *memFS) Stat(p string) (fs.FileInfo, error) {
	name := p[strings.LastIndex(p, "/")+1:]
	if data, ok := m.files[p]; ok {
		return memInfo{name: name, size: int64(len(data)), mode: 0o644}, nil
	}
	if m.dirs[p] {
		return memInfo{name: name, mode: fs.ModeDir | 0o755}, nil
	}
	return nil, fs.ErrNotExist
}

func (m *memFS) ReadDir(p string) ([]fs.FileInfo, error) {
	if !m.dirs[p] {
		return nil, fs.ErrNotExist
	}
	var out []fs.FileInfo
	for name := range m.files {
		if strings.TrimSuffix(name[:strings.LastIndex(name, "/")+1], "/") == strings.TrimSuffix(p, "/") {
			fi, _ := m.Stat(name)
			out = append(out, fi)
		}
	}
	sort.Slice(out, func(a, b int) bool { return out[a].Name() < out[b].Name() })
	return out, nil
}

func (m *memFS) Mkdir(p string, _ fs.FileMode) error { m.dirs[p] = true; return nil }

func (m *memFS) Remove(p string) error {
	if _, ok := m.files[p]; !ok {
		return fs.ErrNotExist
	}
	delete(m.files, p)
	return nil
}

func (m *memFS) Rename(from, to string) error {
	data, ok := m.files[from]
	if !ok {
		return fs.ErrNotExist
	}
	delete(m.files, from)
	m.files[to] = data
	return nil
}

func (m *memFS) Chmod(string, fs.FileMode) error            { return nil }
func (m *memFS) Chtimes(string, time.Time, time.Time) error { return nil }
func (m *memFS) Readlink(string) (string, error)            { return "", fs.ErrInvalid }
func (m *memFS) Symlink(string, string) error               { return nil }
func (m *memFS) Truncate(p string, size int64) error {
	data := m.files[p]
	if size < int64(len(data)) {
		m.files[p] = data[:size]
	}
	return nil
}

// request frames one client packet: type, id, then the fields.
func request(typ byte, id uint32, fields ...any) []byte {
	b := (&builder{}).byte(typ).uint32(id)
	for _, f := range fields {
		switch v := f.(type) {
		case string:
			b.string(v)
		case uint32:
			b.uint32(v)
		case uint64:
			b.uint64(v)
		case []byte:
			b.bytes(v)
		}
	}
	return b.framed()
}

// pipeConn is the server's side of an in-memory session.
type pipeConn struct {
	in  *bytes.Buffer
	out *bytes.Buffer
}

func (c *pipeConn) Read(p []byte) (int, error)  { return c.in.Read(p) }
func (c *pipeConn) Write(p []byte) (int, error) { return c.out.Write(p) }

// replies runs the server over the packets (INIT first) and splits its replies.
func replies(t *testing.T, fsys FileSystem, packets ...[]byte) ([][]byte, error) {
	t.Helper()
	in := &bytes.Buffer{}
	in.Write((&builder{}).byte(fxpInit).uint32(3).framed())
	for _, p := range packets {
		in.Write(p)
	}
	conn := &pipeConn{in: in, out: &bytes.Buffer{}}
	err := New(fsys, "/root", nil).Serve(conn)
	var out [][]byte
	for data := conn.out.Bytes(); len(data) >= 4; {
		n := binary.BigEndian.Uint32(data)
		out = append(out, data[4:4+n])
		data = data[4+n:]
	}
	return out, err
}

// statusOf reads a STATUS reply's code.
func statusOf(t *testing.T, pkt []byte) uint32 {
	t.Helper()
	if pkt[0] != fxpStatus {
		t.Fatalf("reply type %d, want STATUS", pkt[0])
	}
	return binary.BigEndian.Uint32(pkt[5:])
}

func TestUploadAndDownload(t *testing.T) {
	m := newMemFS()
	got, err := replies(t, m,
		request(fxpOpen, 1, "up.bin", openWrite|openCreat|openTrunc, uint32(0)),
		request(fxpWrite, 2, "1", uint64(0), []byte("hello sftp")),
		request(fxpClose, 3, "1"),
		request(fxpOpen, 4, "/root/up.bin", openRead, uint32(0)),
		request(fxpRead, 5, "2", uint64(6), uint32(100)),
		request(fxpRead, 6, "2", uint64(100), uint32(100)))
	if err != nil {
		t.Fatal(err)
	}
	if string(m.files["/root/up.bin"]) != "hello sftp" {
		t.Fatalf("stored %q", m.files["/root/up.bin"])
	}
	if got[0][0] != fxpVersion || got[1][0] != fxpHandle || statusOf(t, got[2]) != statusOK || statusOf(t, got[3]) != statusOK {
		t.Fatalf("open/write/close replies %v", got[:4])
	}
	if got[5][0] != fxpData || !bytes.HasSuffix(got[5], []byte("sftp")) || statusOf(t, got[6]) != statusEOF {
		t.Fatalf("read replies %q / %v", got[5], got[6])
	}
}

func TestRenameRefusesToReplaceButPosixRenameDoes(t *testing.T) {
	m := newMemFS()
	m.files["/root/a"], m.files["/root/b"] = []byte("a"), []byte("b")
	got, _ := replies(t, m, request(fxpRename, 1, "a", "b"), request(fxpExtended, 2, extPosixRename, "a", "b"))
	if statusOf(t, got[1]) != statusFailure || statusOf(t, got[2]) != statusOK || string(m.files["/root/b"]) != "a" {
		t.Fatalf("rename %v / posix-rename %v, b = %q", got[1], got[2], m.files["/root/b"])
	}
}

func TestDirectoryListingIsBatchedThenEOF(t *testing.T) {
	m := newMemFS()
	for i := range dirBatch + 3 {
		m.files["/root/f"+itoaTest(i)] = []byte("x")
	}
	got, _ := replies(t, m, request(fxpOpendir, 1, "."), request(fxpReaddir, 2, "1"), request(fxpReaddir, 3, "1"), request(fxpReaddir, 4, "1"))
	first, second := binary.BigEndian.Uint32(got[2][5:]), binary.BigEndian.Uint32(got[3][5:])
	if first != dirBatch || second != 3 || statusOf(t, got[4]) != statusEOF {
		t.Fatalf("batches %d, %d then %v", first, second, got[4])
	}
}

func itoaTest(i int) string { return padLeft(int64(i), 0) }

func TestHostileInput(t *testing.T) {
	m := newMemFS()
	if _, err := replies(t, m, append(binary.BigEndian.AppendUint32(nil, maxPacket+1), 0)); !errors.Is(err, ErrPacketTooLarge) {
		t.Fatalf("oversized packet: %v", err)
	}
	conn := &pipeConn{in: bytes.NewBuffer(request(fxpOpen, 1, "x", uint32(0), uint32(0))), out: &bytes.Buffer{}}
	if err := New(m, "/", nil).Serve(conn); !errors.Is(err, ErrNoInit) {
		t.Fatalf("no INIT: %v", err)
	}
	got, _ := replies(t, m, (&builder{}).byte(fxpOpen).uint32(7).uint32(1000).framed(), request(99, 8), request(fxpClose, 9, "nope"))
	if statusOf(t, got[1]) != statusBadMessage || statusOf(t, got[2]) != statusOpUnsupported || statusOf(t, got[3]) != statusFailure {
		t.Fatalf("malformed / unknown / bad handle: %v %v %v", got[1], got[2], got[3])
	}
}

func TestHandleLimit(t *testing.T) {
	m := newMemFS()
	m.files["/root/f"] = []byte("x")
	var pkts [][]byte
	for i := range maxHandles + 1 {
		pkts = append(pkts, request(fxpOpen, uint32(i+1), "f", openRead, uint32(0))) // #nosec G115 -- a test count
	}
	got, _ := replies(t, m, pkts...)
	if last := got[len(got)-1]; statusOf(t, last) != statusFailure {
		t.Fatalf("handle %d was granted: %v", maxHandles+1, last)
	}
}

func TestResolveNeverClimbsAboveRoot(t *testing.T) {
	for in, want := range map[string]string{"a": "/root/a", "../../etc/x": "/etc/x", "/../../x": "/x", "": "/root", ".": "/root"} {
		if got := resolve("/root", in); got != want {
			t.Errorf("resolve(%q) = %q, want %q", in, got, want)
		}
	}
}

func TestModesAndNames(t *testing.T) {
	if posixMode(fs.ModeDir|0o755) != modeDir|0o755 || posixMode(fs.ModeSymlink|0o777) != modeSymlink|0o777 || posixMode(0o644) != modeRegular|0o644 {
		t.Fatal("posixMode")
	}
	if !strings.HasPrefix(longName(memInfo{name: "l", mode: fs.ModeSymlink | 0o777}), "lrwxrwxrwx") {
		t.Fatal("a link lists as l")
	}
	if openFlags(openRead|openWrite|openCreat|openTrunc) != os.O_RDWR|os.O_CREATE|os.O_TRUNC {
		t.Fatal("openFlags")
	}
}

func BenchmarkWriteRead(b *testing.B) {
	m := newMemFS()
	data := bytes.Repeat([]byte("x"), 32*1024)
	for b.Loop() {
		in := &bytes.Buffer{}
		in.Write((&builder{}).byte(fxpInit).uint32(3).framed())
		in.Write(request(fxpOpen, 1, "f", openWrite|openCreat, uint32(0)))
		in.Write(request(fxpWrite, 2, "1", uint64(0), data))
		_ = New(m, "/root", nil).Serve(&pipeConn{in: in, out: &bytes.Buffer{}})
	}
}
