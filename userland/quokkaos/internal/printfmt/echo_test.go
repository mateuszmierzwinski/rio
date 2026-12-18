package printfmt

import (
	"reflect"
	"testing"
)

func TestEcho(t *testing.T) {
	cases := []struct {
		args []string
		want string
	}{
		{[]string{"a", "b"}, "a b\n"},
		{[]string{"-n", "a"}, "a"},
		{[]string{"-e", `a\tb`}, "a\tb\n"},
		{[]string{"-eE", `a\tb`}, `a\tb` + "\n"},
		{[]string{"-ne", `a\cb`, "c"}, "a"},
		{[]string{"-e", `x\c`}, "x"},
		{nil, "\n"},
	}
	for _, c := range cases {
		if got := Echo(c.args); got != c.want {
			t.Errorf("Echo(%q) = %q, want %q", c.args, got, c.want)
		}
	}
}

func TestEchoOptionsOf(t *testing.T) {
	words, o := EchoOptionsOf([]string{"-n", "-eE", "-x", "-n"})
	if !reflect.DeepEqual(words, []string{"-x", "-n"}) || o != (EchoOptions{}) {
		t.Errorf("%q %+v", words, o)
	}
	for _, args := range [][]string{{"--", "-n"}, {"-"}, {"a", "-n"}} {
		if words, o := EchoOptionsOf(args); !reflect.DeepEqual(words, args) || o != (EchoOptions{Newline: true}) {
			t.Errorf("%q taken as options: %q %+v", args, words, o)
		}
	}
}

func BenchmarkEcho(b *testing.B) {
	args := []string{"-e", `a\tb`, "c"}
	for b.Loop() {
		Echo(args)
	}
}
