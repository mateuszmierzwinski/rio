package getopt

import (
	"errors"
	"io"
	"reflect"
	"testing"
)

func TestExpandShortFlags(t *testing.T) {
	cases := map[string][]string{
		"-tulpn": {"-t", "-u", "-l", "-p", "-n"},
		"-c4":    {"-c", "4"},
		"-qc4":   {"-q", "-c", "4"},
		"-z":     {"-z"},
		"-tz":    {"-tz"},
		"--long": {"--long"},
	}
	for in, want := range cases {
		if got := ExpandShortFlags([]string{in}, "tulpnq", "c"); !reflect.DeepEqual(got, want) {
			t.Errorf("%s: %v, want %v", in, got, want)
		}
	}
	if got := ExpandShortFlags([]string{"--", "-tu"}, "tu", ""); !reflect.DeepEqual(got, []string{"--", "-tu"}) {
		t.Errorf("after --: %v", got)
	}
}

func TestParseTakesOptionsAnywhere(t *testing.T) {
	fs := NewFlagSet("t", "t [-n N] file", io.Discard)
	n := fs.Int("n", 0, "a number")
	v := fs.Bool("v", false, "verbose")
	ops, err := Parse(fs, []string{"a", "-n5", "b", "-v", "--", "-x"}, "v", "n")
	if err != nil || *n != 5 || !*v || !reflect.DeepEqual(ops, []string{"a", "b", "-x"}) {
		t.Fatalf("%v %v %d %v", ops, err, *n, *v)
	}
}

func TestParseRefusesUnknownOptions(t *testing.T) {
	fs := NewFlagSet("t", "t", io.Discard)
	if _, err := Parse(fs, []string{"-z"}, "", ""); !errors.Is(err, ErrUsage) || ExitStatus(err) != 2 {
		t.Fatalf("%v", err)
	}
	if ExitStatus(errors.New("other")) != 1 {
		t.Fatal("a plain error is not status 1")
	}
}

func BenchmarkExpandShortFlags(b *testing.B) {
	args := []string{"-tulpn", "-c4", "host"}
	for b.Loop() {
		ExpandShortFlags(args, "tulpnq", "c")
	}
}

func BenchmarkSplitCluster(b *testing.B) {
	for b.Loop() {
		splitCluster("tulpn", "tulpn", "", "-tulpn")
	}
}

func TestHelpExitsZero(t *testing.T) {
	fs := NewFlagSet("t", "t", io.Discard)
	_, err := Parse(fs, []string{"--help"}, "", "")
	if !errors.Is(err, ErrHelp) || ExitStatus(err) != 0 {
		t.Fatalf("%v", err)
	}
}

func TestParseError(t *testing.T) {
	if !errors.Is(parseError(errors.New("bad")), ErrUsage) {
		t.Fatal("a bad option is a usage error")
	}
}

func BenchmarkParseError(b *testing.B) {
	err := errors.New("bad")
	for b.Loop() {
		_ = parseError(err)
	}
}
