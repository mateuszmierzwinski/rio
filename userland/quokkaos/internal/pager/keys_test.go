package pager

import (
	"bufio"
	"strings"
	"testing"
)

func TestReadKey(t *testing.T) {
	cases := map[string]rune{
		"q": 'q', "\x1b[A": keyUp, "\x1bOB": keyDown, "\x1b[5~": keyPageUp, "\x1b[6~": keyPageDown,
		"\x1b[1~": keyHome, "\x1b[F": keyEnd, "\x1b[99~": keyIgnore, "\x1bx": keyIgnore, "\x1b": escape,
		"ż": 'ż', "\x03": ctrlC,
	}
	for in, want := range cases {
		if got, err := readKey(bufio.NewReader(strings.NewReader(in))); err != nil || got != want {
			t.Errorf("%q: %U %v, want %U", in, got, err, want)
		}
	}
	for _, cut := range []string{"", "\x1b[", "\x1bO", "\xc5"} {
		if _, err := readKey(bufio.NewReader(strings.NewReader(cut))); err == nil && cut != "\x1bO" {
			t.Errorf("%q: no error", cut)
		}
	}
}

func TestReadKeysClosesAtTheEnd(t *testing.T) {
	var got []rune
	for k := range readKeys(strings.NewReader("ab\x1b[B")) {
		got = append(got, k)
	}
	if string(got[:2]) != "ab" || got[2] != keyDown || len(got) != 3 {
		t.Fatalf("%q", got)
	}
}

func BenchmarkReadKey(b *testing.B) {
	for b.Loop() {
		_, _ = readKey(bufio.NewReader(strings.NewReader("\x1b[6~")))
	}
}
