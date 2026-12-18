package fileinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// run runs the named tool of the package on b.
func run(b *coretest.Bench, name string, args ...string) coretest.Result {
	return b.Run(Tools()[name], "", args...)
}

// expect checks a run's status and its standard output, exactly.
func expect(t *testing.T, r coretest.Result, status int, out string) {
	t.Helper()
	if r.Status != status || r.Out != out {
		t.Fatalf("status %d (want %d)\nout:\n%q\nwant:\n%q\nerr: %q", r.Status, status, r.Out, out, r.Err)
	}
}

func TestToolsNamesEveryCommand(t *testing.T) {
	for _, n := range []string{"ls", "stat", "du", "df", "readlink", "realpath", "basename", "dirname", "mktemp", "pwd"} {
		if Tools()[n] == nil {
			t.Errorf("%s missing", n)
		}
	}
}
