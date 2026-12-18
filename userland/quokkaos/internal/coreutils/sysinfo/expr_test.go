package sysinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestExprValues(t *testing.T) {
	b := coretest.NewBench()
	cases := []struct {
		args   []string
		out    string
		status int
	}{
		{[]string{"5", "+", "3"}, "8", 0}, {[]string{"10", "/", "3"}, "3", 0}, {[]string{"-7", "%", "3"}, "-1", 0},
		{[]string{"2", "*", "3", "+", "1"}, "7", 0}, {[]string{"(", "1", "+", "2", ")", "*", "3"}, "9", 0},
		{[]string{"abc", ":", `a\(.\)`}, "b", 0}, {[]string{"abcd", ":", ".*"}, "4", 0},
		{[]string{"abc", ":", "x"}, "0", 1}, {[]string{"abc", ":", `\(x\)`}, "", 1},
		{[]string{"match", "ab", "a*"}, "1", 0}, {[]string{"length", "héllo"}, "5", 0},
		{[]string{"substr", "hello", "2", "3"}, "ell", 0}, {[]string{"substr", "hello", "0", "3"}, "", 1},
		{[]string{"index", "hello", "lo"}, "3", 0}, {[]string{"index", "hello", "z"}, "0", 1},
		{[]string{"0", "|", "0"}, "0", 1}, {[]string{"", "|", "5"}, "5", 0}, {[]string{"x", "|", "5"}, "x", 0},
		{[]string{"3", "&", "0"}, "0", 1}, {[]string{"3", "&", "4"}, "3", 0},
		{[]string{"2", "<", "10"}, "1", 0}, {[]string{"a", "<", "b"}, "1", 0}, {[]string{"10", "<", "9a"}, "1", 0},
		{[]string{"5", "!=", "5"}, "0", 1}, {[]string{"5", "==", "05"}, "1", 0}, {[]string{"b", ">=", "a"}, "1", 0},
		{[]string{"0", "&", "1", "/", "0"}, "0", 1}, {[]string{"1", "|", "1", "/", "0"}, "1", 0},
		{[]string{"+", "length"}, "length", 0}, {[]string{"--", "-0"}, "-0", 1},
		{[]string{"99999999999999999999", "+", "1"}, "100000000000000000000", 0},
	}
	for _, c := range cases {
		r := b.Run(exprTool{}, "", c.args...)
		if r.Out != c.out+"\n" || r.Status != c.status || r.Err != "" {
			t.Errorf("expr %q = %q %q %d, want %q %d", c.args, r.Out, r.Err, r.Status, c.out, c.status)
		}
	}
}

func TestExprErrors(t *testing.T) {
	b := coretest.NewBench()
	cases := []struct {
		args []string
		err  string
	}{
		{nil, "expr: missing operand\nTry 'expr --help' for more information.\n"},
		{[]string{"1", "+", "a"}, "expr: non-integer argument\n"},
		{[]string{"1", "/", "0"}, "expr: division by zero\n"},
		{[]string{"1", "+"}, "expr: syntax error: missing argument after '+'\n"},
		{[]string{"1", "2"}, "expr: syntax error: unexpected argument '2'\n"},
		{[]string{"(", "1"}, "expr: syntax error: expecting ')' after '1'\n"},
		{[]string{"(", "1", "2"}, "expr: syntax error: expecting ')' instead of '2'\n"},
		{[]string{")"}, "expr: syntax error: unexpected ')'\n"},
		{[]string{"a", ":", `\(a\)\1`}, "*"},
		{[]string{"a", ":", "["}, "*"},
	}
	for _, c := range cases {
		r := b.Run(exprTool{}, "", c.args...)
		if r.Status != 2 || r.Out != "" || (c.err != "*" && r.Err != c.err) {
			t.Errorf("expr %q = %q %q %d, want error %q", c.args, r.Out, r.Err, r.Status, c.err)
		}
	}
}
