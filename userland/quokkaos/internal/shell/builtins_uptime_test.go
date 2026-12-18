package shell

import (
	"io/fs"
	"regexp"
	"strings"
	"syscall"
	"testing"
)

// procFiles is a sandbox whose ReadFile serves fixed /proc files.
type procFiles struct {
	sandboxFS
	files map[string]string
}

func (p procFiles) ReadFile(path string) ([]byte, error) {
	if text, ok := p.files[path]; ok {
		return []byte(text), nil
	}
	return nil, &fs.PathError{Op: "read", Path: path, Err: syscall.ENOENT}
}

// uptimeShell runs one line in a shell over the given /proc files.
func uptimeShell(files map[string]string, line string) (string, string, int) {
	s := New(Config{
		Dir: "/", Stdin: strings.NewReader(""), Procs: sandboxProcs{}, FS: procFiles{files: files},
		Signals: noSignals{},
	})
	var out, errOut lockedBuilder
	st := s.RunLine(line, &out, &errOut)
	return out.String(), errOut.String(), st
}

func TestUptimePrintsTimeUpAndLoad(t *testing.T) {
	out, errOut, st := uptimeShell(map[string]string{
		procUptime: "6931.59 0.00\n", procLoadavg: "0.50 0.25 0.12 2/82 345\n",
	}, "uptime")
	want := regexp.MustCompile(`^ \d\d:\d\d:\d\d up  1:55,  load average: 0\.50, 0\.25, 0\.12\n$`)
	if st != 0 || !want.MatchString(out) {
		t.Fatalf("uptime = %q (%q), status %d", out, errOut, st)
	}
}

func TestUptimeSincePrintsTheBootTime(t *testing.T) {
	out, _, st := uptimeShell(map[string]string{procUptime: "60\n"}, "uptime -s")
	if st != 0 || !regexp.MustCompile(`^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\n$`).MatchString(out) {
		t.Fatalf("uptime -s = %q, status %d", out, st)
	}
}

func TestUptimeFailsWithoutTheKernelFiles(t *testing.T) {
	if _, errOut, st := uptimeShell(map[string]string{}, "uptime"); st != 1 || !strings.Contains(errOut, "uptime") {
		t.Fatalf("no /proc/uptime: status %d, %q", st, errOut)
	}
	files := map[string]string{procUptime: "60\n", procLoadavg: "garbage\n"}
	if _, errOut, st := uptimeShell(files, "uptime"); st != 1 || !strings.Contains(errOut, "load average") {
		t.Fatalf("bad /proc/loadavg: status %d, %q", st, errOut)
	}
}
