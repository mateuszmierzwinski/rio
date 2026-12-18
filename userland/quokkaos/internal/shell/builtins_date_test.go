package shell

import (
	"regexp"
	"strings"
	"testing"
	"time"
)

func TestDatePrintsTheDefaultFormat(t *testing.T) {
	out, errOut, st := uptimeShell(nil, "date -u")
	want := regexp.MustCompile(`^[A-Z][a-z]{2} [A-Z][a-z]{2} [ 1-3]\d \d\d:\d\d:\d\d UTC \d{4}\n$`)
	if st != 0 || !want.MatchString(out) {
		t.Fatalf("date -u = %q (%q), status %d", out, errOut, st)
	}
}

func TestDatePrintsAFormat(t *testing.T) {
	out, _, st := uptimeShell(nil, "date -u +%F")
	if st != 0 || out != time.Now().UTC().Format("2006-01-02")+"\n" {
		t.Fatalf("date +%%F = %q, status %d", out, st)
	}
}

func TestDateRefusesAnUnknownOption(t *testing.T) {
	if _, errOut, st := uptimeShell(nil, "date -s 12:00"); st != 1 || !strings.Contains(errOut, "-s") {
		t.Fatalf("date -s: status %d, %q", st, errOut)
	}
}
