package sysinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestEcho(t *testing.T) {
	b := coretest.NewBench()
	cases := []struct {
		args []string
		want string
	}{
		{nil, "\n"},
		{[]string{"a", "b"}, "a b\n"},
		{[]string{"-n", "a"}, "a"},
		{[]string{"-e", `a\tb\x41\0102`}, "a\tbAB\n"},
		{[]string{"-E", `a\tb`}, `a\tb` + "\n"},
		{[]string{"-ne", `x\cy`, "z"}, "x"},
		{[]string{"-e", `x\cy`}, "x"},
		{[]string{"-x", "a"}, "-x a\n"},
		{[]string{"-n", "-e", "--", "a"}, "-- a"},
		{[]string{"-eE", `\n`}, `\n` + "\n"},
	}
	for _, c := range cases {
		r := b.Run(echoTool{}, "", c.args...)
		if r.Out != c.want || r.Status != 0 {
			t.Errorf("echo %q = %q %d, want %q", c.args, r.Out, r.Status, c.want)
		}
	}
}
