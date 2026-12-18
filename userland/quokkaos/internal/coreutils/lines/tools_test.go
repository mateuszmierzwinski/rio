package lines

import (
	"sort"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// run runs the named command on a fresh bench.
func run(t *testing.T, name, stdin string, args ...string) coretest.Result {
	t.Helper()
	return coretest.NewBench().Run(Tools()[name], stdin, args...)
}

// want fails t unless r printed out to standard output with status.
func want(t *testing.T, r coretest.Result, out string, status int) {
	t.Helper()
	if r.Out != out || r.Status != status {
		t.Errorf("got %q (status %d, stderr %q), want %q (status %d)", r.Out, r.Status, r.Err, out, status)
	}
}

func TestToolsListsEveryCommand(t *testing.T) {
	var names []string
	for n := range Tools() {
		names = append(names, n)
	}
	sort.Strings(names)
	if got := strings.Join(names, " "); got != "cat expand fold head nl rev seq tac tail tee unexpand wc yes" {
		t.Errorf("tools: %s", got)
	}
}

func TestEveryCommandRefusesAnUnknownOption(t *testing.T) {
	for name := range Tools() {
		if name == "yes" || name == "seq" {
			continue
		}
		if r := run(t, name, "", "--no-such-option"); r.Status != 2 || r.Err == "" {
			t.Errorf("%s: status %d, stderr %q", name, r.Status, r.Err)
		}
	}
}

func TestEveryReaderReportsAMissingFile(t *testing.T) {
	for _, name := range []string{"cat", "tac", "head", "tail", "wc", "nl", "rev", "fold", "expand", "unexpand"} {
		r := run(t, name, "", "/nope")
		if r.Status != 1 || r.Err != name+": /nope: No such file or directory\n" {
			t.Errorf("%s: status %d, stderr %q", name, r.Status, r.Err)
		}
	}
}
