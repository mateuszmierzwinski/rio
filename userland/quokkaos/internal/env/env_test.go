package env

import (
	"errors"
	"strings"
	"testing"
)

// The precedence is the point of having three layers: conf.d is the admin's
// and must survive a package upgrade that rewrites init.d.
func TestConfdBeatsTheServiceFileWhichBeatsTheBase(t *testing.T) {
	got, err := Merge(
		map[string]string{"PATH": "/bin", "HOME": "/", "USER": "root"},
		map[string]string{"PATH": "/from/service", "A": "service"},
		map[string]string{"PATH": "/from/confd", "B": "confd"},
	)
	if err != nil {
		t.Fatalf("Merge: %v", err)
	}
	if got["PATH"] != "/from/confd" {
		t.Fatalf("PATH = %q, want conf.d to win", got["PATH"])
	}
	if got["A"] != "service" || got["B"] != "confd" || got["USER"] != "root" {
		t.Fatalf("merged = %v", got)
	}
}

// conf.d may refer to a value the service file defined. The reverse must not
// work, because the layers are ordered and a service file cannot know what
// an admin will later add.
func TestAForwardReferenceIsAnErrorAndABackwardOneIsNot(t *testing.T) {
	ok, err := Merge(
		map[string]string{"HOME": "/home/www"},
		map[string]string{"ROOT": "/srv"},
		map[string]string{"DOCS": "${ROOT}/docs", "CACHE": "${HOME}/cache"},
	)
	if err != nil {
		t.Fatalf("a backward reference failed: %v", err)
	}
	if ok["DOCS"] != "/srv/docs" || ok["CACHE"] != "/home/www/cache" {
		t.Fatalf("expanded = %q and %q", ok["DOCS"], ok["CACHE"])
	}
	_, err = Merge(nil, map[string]string{"EARLY": "${LATE}"}, map[string]string{"LATE": "x"})
	var undefined *UndefinedError
	if !errors.As(err, &undefined) || undefined.Name != "LATE" {
		t.Fatalf("err = %#v, want LATE undefined", err)
	}
}

// Nothing but the braced form expands. Everything else is literal, because
// there is no shell and a value that looks expandable but is not would be a
// silent misconfiguration.
func TestOnlyTheBracedFormExpands(t *testing.T) {
	defined := map[string]string{"VAR": "value"}
	for _, c := range []struct{ in, want string }{
		{"${VAR}", "value"},
		{"a${VAR}b", "avalueb"},
		{"${VAR}${VAR}", "valuevalue"},
		{"$VAR", "$VAR"},
		{"$(echo hi)", "$(echo hi)"},
		{"`echo hi`", "`echo hi`"},
		{`\${VAR}`, `\value`},
		{"~/x", "~/x"},
		{"*", "*"},
		{"a:b", "a:b"},
		{"", ""},
	} {
		got, err := Expand(c.in, defined)
		if err != nil {
			t.Fatalf("Expand(%q): %v", c.in, err)
		}
		if got != c.want {
			t.Fatalf("Expand(%q) = %q, want %q", c.in, got, c.want)
		}
	}
}

func TestAnUnclosedBraceIsRejected(t *testing.T) {
	_, err := Expand("${VAR", map[string]string{"VAR": "v"})
	var unterminated *UnterminatedError
	if !errors.As(err, &unterminated) {
		t.Fatalf("err = %#v, want unterminated", err)
	}
}

// A name execve could not carry must be refused here rather than produce an
// environment entry nothing can parse back apart.
func TestNamesExecveCouldNotCarry(t *testing.T) {
	for _, bad := range []string{"", "A=B", "A\x00B"} {
		_, err := Merge(nil, map[string]string{bad: "x"}, nil)
		var name *BadNameError
		if !errors.As(err, &name) {
			t.Fatalf("accepted the name %q", bad)
		}
	}
}

// Within one layer, keys are applied in sorted order so that a value
// referring to a sibling behaves identically on every boot. Map iteration
// order would otherwise decide it by chance, and the failure would appear
// once in some number of boots.
func TestOneLayerIsAppliedInADeterministicOrder(t *testing.T) {
	for i := 0; i < 50; i++ {
		got, err := Merge(nil, map[string]string{"AAA": "first", "BBB": "${AAA}/second"}, nil)
		if err != nil {
			t.Fatalf("Merge: %v", err)
		}
		if got["BBB"] != "first/second" {
			t.Fatalf("BBB = %q on run %d", got["BBB"], i)
		}
	}
}

// Flatten is sorted for the same reason: two boots of one configuration
// produce byte-identical environments.
func TestFlattenIsSortedKeyValue(t *testing.T) {
	got := Flatten(map[string]string{"B": "2", "A": "1", "C": "3"})
	if strings.Join(got, " ") != "A=1 B=2 C=3" {
		t.Fatalf("Flatten = %q", got)
	}
}

func TestTheBaseIsMinimalAndNamesTheUser(t *testing.T) {
	got := Base("/home/www", "www")
	if len(got) != 3 || got["USER"] != "www" || got["HOME"] != "/home/www" {
		t.Fatalf("Base = %v", got)
	}
	if !strings.Contains(got["PATH"], "/usr/bin") {
		t.Fatalf("PATH = %q", got["PATH"])
	}
}

func BenchmarkMerge(b *testing.B) {
	base := Base("/root", "root")
	file := map[string]string{"GOMAXPROCS": "2", "ROOT": "/srv"}
	confd := map[string]string{"DOCS": "${ROOT}/docs"}
	for b.Loop() {
		_, _ = Merge(base, file, confd)
	}
}

func BenchmarkExpand(b *testing.B) {
	defined := map[string]string{"ROOT": "/srv"}
	for b.Loop() {
		_, _ = Expand("${ROOT}/docs/${ROOT}", defined)
	}
}

func BenchmarkFlatten(b *testing.B) {
	m := Base("/root", "root")
	for b.Loop() {
		_ = Flatten(m)
	}
}
