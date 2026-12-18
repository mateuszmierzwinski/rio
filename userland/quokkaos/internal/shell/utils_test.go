package shell

import (
	"errors"
	"io"
	"io/fs"
	"syscall"
	"testing"
)

func TestErrText(t *testing.T) {
	pe := &fs.PathError{Op: "open", Path: "/x", Err: syscall.ENOENT}
	if got := errText(pe); got != "No such file or directory" {
		t.Errorf("ENOENT: %q", got)
	}
	if got := errText(&fs.PathError{Op: "open", Path: "/x", Err: syscall.Errno(200)}); got == "" {
		t.Error("unknown errno has no text")
	}
	if got := errText(errors.New("plain")); got != "plain" {
		t.Errorf("plain error: %q", got)
	}
}

func BenchmarkErrText(b *testing.B) {
	pe := &fs.PathError{Op: "open", Path: "/x", Err: syscall.EACCES}
	for b.Loop() {
		errText(pe)
	}
}

func TestAbsPath(t *testing.T) {
	if absPath("/a", "b/../c") != "/a/c" || absPath("/a", "/x/./y") != "/x/y" {
		t.Fatal("absPath")
	}
	if absPath("/a", "") != "/a" {
		t.Fatal("empty path is the directory")
	}
}

func BenchmarkAbsPath(b *testing.B) {
	for b.Loop() {
		absPath("/var/lib", "../run/x.pid")
	}
}

// countingCloser counts Close calls and fails them.
type countingCloser struct{ n *int }

func (c countingCloser) Close() error { *c.n++; return errors.New("close failed") }

func TestCloseAllAndFlatten(t *testing.T) {
	n := 0
	all := flatten([][]io.Closer{{countingCloser{&n}}, nil, {countingCloser{&n}, countingCloser{&n}}})
	if len(all) != 3 {
		t.Fatalf("flatten: %d", len(all))
	}
	closeAll(all)
	if n != 3 {
		t.Fatalf("closed %d, a failing close must not stop the rest", n)
	}
	closeAll(nil)
	if flatten(nil) != nil {
		t.Fatal("flatten(nil)")
	}
}

func BenchmarkCloseAll(b *testing.B) {
	n := 0
	cs := []io.Closer{countingCloser{&n}, countingCloser{&n}}
	for b.Loop() {
		closeAll(cs)
	}
}

func BenchmarkFlatten(b *testing.B) {
	lists := [][]io.Closer{{nil, nil}, {nil}}
	for b.Loop() {
		flatten(lists)
	}
}

func TestSmallPredicates(t *testing.T) {
	if boolStatus(true) != 0 || boolStatus(false) != 1 {
		t.Error("boolStatus")
	}
	if !isName("a_1") || isName("1a") || isName("") || isName("a-b") {
		t.Error("isName")
	}
	if !isAllDigits("0123") || isAllDigits("") || isAllDigits("1x") {
		t.Error("isAllDigits")
	}
	if firstByte("abc") != "a" || firstByte("") != "" {
		t.Error("firstByte")
	}
	if onOff(true) != "on" || onOff(false) != "off" || optionSign(true) != '-' || optionSign(false) != '+' {
		t.Error("onOff/optionSign")
	}
}

func BenchmarkBoolStatus(b *testing.B) {
	for b.Loop() {
		boolStatus(false)
	}
}

func BenchmarkIsName(b *testing.B) {
	for b.Loop() {
		isName("SSHD_CONFDIR")
	}
}

func BenchmarkIsAllDigits(b *testing.B) {
	for b.Loop() {
		isAllDigits("123456")
	}
}

func BenchmarkFirstByte(b *testing.B) {
	for b.Loop() {
		firstByte(" \t\n")
	}
}

func BenchmarkOnOff(b *testing.B) {
	for b.Loop() {
		onOff(true)
	}
}

func BenchmarkOptionSign(b *testing.B) {
	for b.Loop() {
		optionSign(false)
	}
}

func TestTrimPrefixAndSuffix(t *testing.T) {
	cases := []struct {
		val, pat string
		suffix   bool
		long     bool
		want     string
	}{
		{"/usr/local/bin", "*/", false, false, "usr/local/bin"},
		{"/usr/local/bin", "*/", false, true, "bin"},
		{"a.tar.gz", ".*", true, false, "a.tar"},
		{"a.tar.gz", ".*", true, true, "a"},
		{"abc", "z*", false, true, "abc"},
		{"abc", "", false, false, "abc"},
		{"a*b", `a\*`, false, false, "b"},
		{"abc", "abc", true, false, ""},
		{"", "*", false, true, ""},
	}
	for _, c := range cases {
		got := trimPrefix(c.val, c.pat, c.long)
		if c.suffix {
			got = trimSuffix(c.val, c.pat, c.long)
		}
		if got != c.want {
			t.Errorf("trim(%q, %q, suffix %v, long %v) = %q, want %q", c.val, c.pat, c.suffix, c.long, got, c.want)
		}
	}
}

func BenchmarkTrimPrefix(b *testing.B) {
	for b.Loop() {
		trimPrefix("/etc/init.d/net.eth0", "*/", true)
	}
}

func BenchmarkTrimSuffix(b *testing.B) {
	for b.Loop() {
		trimSuffix("archive.tar.gz", ".*", true)
	}
}

func TestQuoting(t *testing.T) {
	for in, want := range map[string]string{"plain": "plain", "": "''", "a b": "'a b'", "it's": `'it'\''s'`, "*": "'*'", "#x": "'#x'", "a=b": "a=b"} {
		if got := traceQuote(in); got != want {
			t.Errorf("traceQuote(%q) = %q, want %q", in, got, want)
		}
	}
	if singleQuote("a=b") != "'a=b'" || singleQuote("ok") != "ok" {
		t.Error("singleQuote")
	}
	if doubleQuote(`a"$b\c`+"`") != `"a\"\$b\\c\`+"`"+`"` {
		t.Errorf("doubleQuote: %s", doubleQuote(`a"$b\c`+"`"))
	}
}

func BenchmarkTraceQuote(b *testing.B) {
	for b.Loop() {
		traceQuote("it's a test")
	}
}

func BenchmarkSingleQuote(b *testing.B) {
	for b.Loop() {
		singleQuote("value with spaces")
	}
}

func BenchmarkDoubleQuote(b *testing.B) {
	for b.Loop() {
		doubleQuote(`say "$x"`)
	}
}

func TestPasswdHome(t *testing.T) {
	passwd := "root:x:0:0:root:/root:/bin/sh\nbroken line\nquokka:x:1000:1000::/home/quokka:/bin/sh\n"
	if h, ok := passwdHome(passwd, "quokka"); !ok || h != "/home/quokka" {
		t.Fatalf("quokka: %q %v", h, ok)
	}
	if _, ok := passwdHome(passwd, "nobody"); ok {
		t.Fatal("unknown user found")
	}
	if _, ok := passwdHome(passwd, "broken line"); ok {
		t.Fatal("malformed line matched")
	}
}

func BenchmarkPasswdHome(b *testing.B) {
	passwd := "root:x:0:0:root:/root:/bin/sh\nquokka:x:1000:1000::/home/quokka:/bin/sh\n"
	for b.Loop() {
		passwdHome(passwd, "quokka")
	}
}

func TestEndsInContinuation(t *testing.T) {
	yes := []string{"echo a \\\n", "\\\n", "echo a\necho b \\\n", "echo \\\\\\\n"}
	no := []string{"echo a\n", "echo a \\", "echo \\\\\n", "echo 'a \\\n", "echo # note \\\n", ""}
	for _, s := range yes {
		if !endsInContinuation(s) {
			t.Errorf("%q should continue", s)
		}
	}
	for _, s := range no {
		if endsInContinuation(s) {
			t.Errorf("%q should not continue", s)
		}
	}
}

func BenchmarkEndsInContinuation(b *testing.B) {
	for b.Loop() {
		endsInContinuation("echo one two \\\n")
	}
}
