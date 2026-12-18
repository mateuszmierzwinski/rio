package shell

import (
	"io/fs"
	"strings"
	"testing"
	"time"
)

// binFS is a sandbox holding one executable program, /bin/<name>.
type binFS struct {
	sandboxFS
	name string
}

// programInfo is a regular executable file.
type programInfo struct{ name string }

func (p programInfo) Name() string       { return p.name }
func (p programInfo) Size() int64        { return 1 }
func (p programInfo) Mode() fs.FileMode  { return 0o755 }
func (p programInfo) ModTime() time.Time { return time.Time{} }
func (p programInfo) IsDir() bool        { return false }
func (p programInfo) Sys() any           { return nil }

func (b binFS) Stat(p string) (fs.FileInfo, error) {
	if p == "/bin/"+b.name {
		return programInfo{name: b.name}, nil
	}
	return b.sandboxFS.Stat(p)
}

func (b binFS) Access(p string, _ uint32) bool { return p == "/bin/"+b.name }

// runWith runs line in a shell whose PATH is /bin over fsys.
func runWith(fsys interface {
	Stat(string) (fs.FileInfo, error)
}, line string) (string, string, int) {
	var s *Shell
	switch f := fsys.(type) {
	case binFS:
		s = New(Config{Dir: "/", Stdin: strings.NewReader(""), Procs: sandboxProcs{}, FS: f, Signals: noSignals{}})
	default:
		s = New(Config{Dir: "/", Stdin: strings.NewReader(""), Procs: sandboxProcs{}, FS: sandboxFS{}, Signals: noSignals{}})
	}
	var out, errOut lockedBuilder
	st := s.RunLine("PATH=/bin; "+line, &out, &errOut)
	return out.String(), errOut.String(), st
}

func TestAFallbackBuiltinYieldsToAProgramOnPath(t *testing.T) {
	out, _, st := runWith(sandboxFS{}, "date -u +%Y")
	if st != 0 || len(out) != 5 {
		t.Fatalf("no /bin/date: the built-in should run: %d %q", st, out)
	}
	out, errOut, st := runWith(binFS{name: "date"}, "date -u +%Y")
	if st == 0 || out != "" || errOut == "" {
		t.Fatalf("with /bin/date the program should run (and fail to start here): %d %q %q", st, out, errOut)
	}
	if out, _, _ := runWith(binFS{name: "date"}, "type date"); !strings.Contains(out, "/bin/date") {
		t.Fatalf("type date: %q", out)
	}
}

func TestOrdinaryBuiltinsStayBuiltins(t *testing.T) {
	if out, _, st := runWith(binFS{name: "echo"}, "echo hi"); st != 0 || out != "hi\n" {
		t.Fatalf("echo with /bin/echo present: %d %q", st, out)
	}
}
