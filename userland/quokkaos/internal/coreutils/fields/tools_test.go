package fields

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// run runs the named command of the package on a fresh bench.
func run(t *testing.T, name, stdin string, args ...string) coretest.Result {
	t.Helper()
	return coretest.NewBench().Run(Tools()[name], stdin, args...)
}

// expect fails t unless r printed want, nothing on standard error, and status 0.
func expect(t *testing.T, r coretest.Result, want string) {
	t.Helper()
	if r.Out != want || r.Status != 0 || r.Err != "" {
		t.Errorf("got out %q err %q status %d; want %q", r.Out, r.Err, r.Status, want)
	}
}

// expectFail fails t unless r ended with status and printed errWant.
func expectFail(t *testing.T, r coretest.Result, status int, errWant string) {
	t.Helper()
	if r.Status != status || r.Err != errWant {
		t.Errorf("got status %d err %q; want %d %q", r.Status, r.Err, status, errWant)
	}
}

func TestToolsNamesEveryCommand(t *testing.T) {
	for _, n := range []string{"sort", "uniq", "cut", "paste", "tr", "comm", "join", "shuf", "split"} {
		if Tools()[n] == nil {
			t.Errorf("%s missing", n)
		}
	}
}

// newBench is a fresh bench, for tests that need fixtures.
func newBench() *coretest.Bench { return coretest.NewBench() }
