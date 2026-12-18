package regress

import (
	"slices"
	"strings"
	"testing"
)

// The baseline is what Matt confirmed (plan B6.1, docs/gpu/go-regression.md).
// These tests pin it, so the gate cannot quietly check less: changing what
// they expect needs the same OK as changing the baseline.

func TestBaselineServicesAreTheConfirmedOnes(t *testing.T) {
	want := []string{"hostname", "timesyncd", "qmcd", "sshd", "statsd"}
	if got := DefaultBaseline().Services; !slices.Equal(got, want) {
		t.Fatalf("services = %v, want %v", got, want)
	}
}

func TestBaselineHTTPChecksStatsdAndQmcd(t *testing.T) {
	http := DefaultBaseline().HTTP
	if len(http) != 2 {
		t.Fatalf("%d HTTP checks, want 2", len(http))
	}
	ports := map[int]bool{}
	for _, h := range http {
		ports[h.Port] = true
		if h.WantCode != 200 || !strings.HasPrefix(h.Path, "/") {
			t.Errorf("%s: code %d path %q", h.Name, h.WantCode, h.Path)
		}
	}
	if !ports[8088] || !ports[9910] {
		t.Errorf("ports %v, want statsd 8088 and qmcd 9910", ports)
	}
}

func TestBaselineCommandsAreUniqueAndComplete(t *testing.T) {
	cmds := DefaultBaseline().Commands
	if len(cmds) != 35 {
		t.Fatalf("%d commands, want 35 (20 programs' -h, 15 user commands)", len(cmds))
	}
	seen := map[string]bool{}
	for _, c := range cmds {
		if seen[c.Name] {
			t.Errorf("duplicate check name %q", c.Name)
		}
		seen[c.Name] = true
		if strings.TrimSpace(c.Command) == "" {
			t.Errorf("%s: empty command", c.Name)
		}
	}
	for _, p := range []string{"/sbin/init", "/bin/sshd", "/bin/statsd", "/bin/qmcd", "/bin/nanog", "/bin/sh"} {
		if !seen[p+" -h"] {
			t.Errorf("no -h check for %s", p)
		}
	}
}

func TestBaselineHelpChecksUseAbsolutePathsAndDiscardOutput(t *testing.T) {
	for _, c := range daemonHelp() {
		if !strings.HasPrefix(c.Command, "/") {
			t.Errorf("%s: %q is not an absolute path", c.Name, c.Command)
		}
		if !strings.Contains(c.Command, "</dev/null") {
			t.Errorf("%s: stdin not closed, a program could wait for input", c.Name)
		}
	}
}

// TestBaselineIsFreshEachCall guards the gate against a caller that edits
// the table it was given: the next call must still return the original.
func TestBaselineIsFreshEachCall(t *testing.T) {
	first := DefaultBaseline()
	first.Services[0] = "changed"
	first.Commands[0].Command = "changed"
	second := DefaultBaseline()
	if second.Services[0] != "hostname" || second.Commands[0].Command == "changed" {
		t.Fatal("DefaultBaseline shares its slices between calls")
	}
}

func BenchmarkDefaultBaseline(b *testing.B) {
	for b.Loop() {
		_ = DefaultBaseline()
	}
}
