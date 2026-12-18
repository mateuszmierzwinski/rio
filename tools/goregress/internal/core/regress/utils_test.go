package regress

import (
	"reflect"
	"strings"
	"testing"
)

// rcStatusSample is rc-status's output on the board (2026-12-18).
const rcStatusSample = "Runlevel: boot\n hostname   [ started ]  \n timesyncd  [ started ]  \n" +
	"Runlevel: default\n qmcd    [ started ]  \n sshd    [ stopped ]  \n statsd  [ started ]  \n"

func TestServiceStatesReadsEveryServiceLine(t *testing.T) {
	got := ServiceStates(rcStatusSample)
	want := map[string]string{"hostname": "started", "timesyncd": "started", "qmcd": "started",
		"sshd": "stopped", "statsd": "started"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("ServiceStates = %v, want %v", got, want)
	}
}

func TestServiceStatesSkipsWhatIsNotAServiceLine(t *testing.T) {
	for _, line := range []string{"Runlevel: boot", "", "[ started ]", "two words [ started ]", "x [ ]", "]y["} {
		if got := ServiceStates(line); len(got) != 0 {
			t.Errorf("ServiceStates(%q) = %v, want none", line, got)
		}
	}
}

func TestNotStartedNamesStoppedAndMissing(t *testing.T) {
	got := NotStarted(ServiceStates(rcStatusSample), []string{"sshd", "qmcd", "ghost"})
	want := []string{"ghost (missing)", "sshd (stopped)"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("NotStarted = %v, want %v", got, want)
	}
}

func TestNotStartedIsEmptyWhenAllStarted(t *testing.T) {
	if got := NotStarted(ServiceStates(rcStatusSample), []string{"hostname", "qmcd"}); len(got) != 0 {
		t.Fatalf("NotStarted = %v, want none", got)
	}
}

func TestStripTerminalRemovesEscapesAndCarriageReturns(t *testing.T) {
	in := "\x1b[2J\x1b[1;1HFile Name to Write: \x1b[7m/tmp/x\x1b[0m\r\n\x1b(BWrote 1 lines"
	if got := StripTerminal(in); got != "File Name to Write: /tmp/x\nWrote 1 lines" {
		t.Fatalf("StripTerminal = %q", got)
	}
}

func TestStripTerminalSurvivesTruncatedEscapes(t *testing.T) {
	for _, in := range []string{"\x1b", "abc\x1b[", "abc\x1b[12;3"} {
		if got := StripTerminal(in); strings.ContainsRune(got, 0x1b) {
			t.Errorf("StripTerminal(%q) = %q, still has ESC", in, got)
		}
	}
}

func TestTruncateKeepsShortAndMarksCut(t *testing.T) {
	if got := Truncate("abc", 3); got != "abc" {
		t.Errorf("Truncate short = %q", got)
	}
	if got := Truncate("abcdef", 3); got != "abc…" {
		t.Errorf("Truncate long = %q", got)
	}
	if got := Truncate("", 0); got != "" {
		t.Errorf("Truncate empty = %q", got)
	}
}

func TestHTTPURL(t *testing.T) {
	if got := HTTPURL("192.168.86.20", 9910, "/v1/health"); got != "http://192.168.86.20:9910/v1/health" {
		t.Fatalf("HTTPURL = %q", got)
	}
	if got := HTTPURL("b", 0, ""); got != "http://b:0" {
		t.Fatalf("HTTPURL zero = %q", got)
	}
}

func BenchmarkServiceStates(b *testing.B) {
	for b.Loop() {
		ServiceStates(rcStatusSample)
	}
}

func BenchmarkNotStarted(b *testing.B) {
	states := ServiceStates(rcStatusSample)
	wanted := []string{"hostname", "timesyncd", "qmcd", "sshd", "statsd"}
	for b.Loop() {
		NotStarted(states, wanted)
	}
}

func BenchmarkStripTerminal(b *testing.B) {
	in := strings.Repeat("\x1b[1;1Htext\x1b[0m\r\n", 200)
	for b.Loop() {
		StripTerminal(in)
	}
}

func BenchmarkTruncate(b *testing.B) {
	s := strings.Repeat("x", 1000)
	for b.Loop() {
		Truncate(s, 400)
	}
}

func BenchmarkHTTPURL(b *testing.B) {
	for b.Loop() {
		HTTPURL("192.168.86.20", 9910, "/v1/health")
	}
}

func TestValidScratchPathAcceptsPlainAbsolutePaths(t *testing.T) {
	for _, p := range []string{"/tmp/goregress-nanog.txt", "/tmp/a_b.c", "/x/y/z"} {
		if !ValidScratchPath(p) {
			t.Errorf("ValidScratchPath(%q) = false, want true", p)
		}
	}
}

func TestValidScratchPathRefusesWhatAShellWouldInterpret(t *testing.T) {
	for _, p := range []string{"", "/", "tmp/x", "/tmp/x; reboot", "/tmp/$(id)", "/tmp/`id`", "/tmp/a b",
		"/tmp/../etc/passwd", "/tmp/x|sh", "/tmp/x\nreboot", "/tmp/*", "/" + strings.Repeat("a", 300)} {
		if ValidScratchPath(p) {
			t.Errorf("ValidScratchPath(%q) = true, want false", p)
		}
	}
}

func BenchmarkValidScratchPath(b *testing.B) {
	for b.Loop() {
		ValidScratchPath("/tmp/goregress-nanog.txt")
	}
}
