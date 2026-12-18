package fields

import (
	"context"
	"io"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// endless is an input that never ends: the same byte for ever.
type endless byte

func (e endless) Read(p []byte) (int, error) {
	for i := range p {
		p[i] = byte(e)
	}
	return len(p), nil
}

// counted is an input of n bytes of c, made as it is read.
type counted struct {
	c byte
	n int
}

func (r *counted) Read(p []byte) (int, error) {
	if r.n == 0 {
		return 0, io.EOF
	}
	k := min(len(p), r.n)
	for i := range p[:k] {
		p[i] = r.c
	}
	r.n -= k
	return k, nil
}

// runCtx runs a command on stdin under ctx, its output thrown away.
func runCtx(ctx context.Context, name string, stdin io.Reader, args ...string) (int, string) {
	var errOut strings.Builder
	env := &coreutils.Env{Stdin: stdin, Stdout: io.Discard, Stderr: &errOut, FS: coretest.NewMemFS(),
		Sys: coretest.NewSys()}
	return Tools()[name].Run(ctx, env, args), errOut.String()
}

// TestEndlessInputStopsWithContext: commands reading standard input for
// ever (tr, uniq, cut, paste, shuf -r) end when their context does.
func TestEndlessInputStopsWithContext(t *testing.T) {
	cases := map[string][]string{"tr": {"a", "b"}, "uniq": nil, "cut": {"-b1"}, "paste": nil,
		"shuf": {"-r", "-e", "x"}, "split": {"-b", "1M", "-", "/tmp/p"}}
	for name, args := range cases {
		ctx, cancel := context.WithTimeout(context.Background(), 100*time.Millisecond)
		done := make(chan int, 1) // buffered: the goroutine never blocks on a test that gave up
		go func() {
			st, _ := runCtx(ctx, name, endless('\n'), args...)
			done <- st
		}()
		select {
		case st := <-done:
			if st == 0 {
				t.Errorf("%s: status 0 after cancellation", name)
			}
		case <-time.After(10 * time.Second):
			t.Errorf("%s: did not stop", name)
		}
		cancel()
	}
}

// TestTrStreamsAHugeLine: tr holds one block, not the line, so 64 MiB
// without a newline passes through.
func TestTrStreamsAHugeLine(t *testing.T) {
	st, errOut := runCtx(context.Background(), "tr", &counted{c: 'a', n: 64 << 20}, "-d", "a")
	if st != 0 || errOut != "" {
		t.Errorf("status %d %q", st, errOut)
	}
}

// TestShufRefusesAHugePermutation: a full permutation of a vast range is
// refused rather than allocated; with -n it costs only n.
func TestShufRefusesAHugePermutation(t *testing.T) {
	expectFail(t, run(t, "shuf", "", "-i", "0-18446744073709551614"), 1, "shuf: memory exhausted\n")
	expectFail(t, run(t, "shuf", "", "-i", "0-18446744073709551615"), 1,
		"shuf: invalid input range: '0-18446744073709551615'\n")
	if r := run(t, "shuf", "", "-i", "0-18446744073709551614", "-n", "2"); r.Status != 0 || strings.Count(r.Out, "\n") != 2 {
		t.Errorf("-n 2: %q %d", r.Out, r.Status)
	}
}

// TestTrRefusesAHugeRepeat: [c*n] cannot ask for gigabytes.
func TestTrRefusesAHugeRepeat(t *testing.T) {
	expectFail(t, run(t, "tr", "", "a", "[b*99999999999]"), 1, "tr: invalid repeat count '99999999999' in [c*n] construct\n")
}

// TestMalformedSetsAndKeysNeverPanic: hostile SETs, KEYDEFs, LISTs and
// specs are refused or read, never a crash.
func TestMalformedSetsAndKeysNeverPanic(t *testing.T) {
	for _, set := range []string{"[", "[:", "[:]", "[::]", "[=", "[=a", "[==]", `\`, "a-", "-", "[a*", "[*]", "[a*]]",
		`\777`, `[\*5]`, "]", "[]*]", "z-", `\-\`, "[:alpha", "[a-]"} {
		run(t, "tr", "abc\n", set, "x")
		run(t, "tr", "abc\n", "-d", set)
		run(t, "tr", "abc\n", "a", set)
	}
	for _, key := range []string{"", ",", "1,", "1.", ".1", "1.1.1", "99999999999999999999", "1.99999999999999999999",
		"2,1", "1,1.99999999999999999999", "1n,1g", "-1"} {
		run(t, "sort", "a b\nc d\n", "-k", key)
		run(t, "sort", "a b\nc d\n", "-t:", "-k", key)
	}
	for _, list := range []string{"", ",", "-", "--", "1-2-3", "99999999999999999999", "99999999999999999999-",
		"0-", "-0", "a"} {
		run(t, "cut", "abc\n", "-b", list)
		run(t, "cut", "a\tb\n", "-f", list, "--complement")
	}
	for _, spec := range []string{"", ",", "0.1", "1.", "1.0", "2.99999999999999999999", "1.2.3"} {
		run(t, "join", "a b\n", "-o", spec, "-", "-")
	}
	run(t, "uniq", "a b\na b\n", "-s", "9223372036854775807", "-f", "9223372036854775807")
}

// TestSplitNeverOverwritesItsInput: a piece name that is the input, or a
// link to it, stops split before it truncates the input.
func TestSplitNeverOverwritesItsInput(t *testing.T) {
	b := newBench()
	b.FS.WriteFile("/w/in", "1\n2\n", 0o644)
	if err := b.FS.Symlink("in", "/w/xaa"); err != nil {
		t.Fatal(err)
	}
	b.FS.Cwd = "/w"
	expectFail(t, b.Run(Tools()["split"], "", "-l", "1", "in"), 1, "split: 'xaa' would overwrite input; aborting\n")
	if b.FS.Content("/w/in") != "1\n2\n" {
		t.Errorf("input changed: %q", b.FS.Content("/w/in"))
	}
	expectFail(t, b.Run(Tools()["split"], "", "--additional-suffix=/../../etc/x", "in"), 2,
		"split: invalid suffix '/../../etc/x', contains directory separator\nTry 'split --help' for more information.\n")
}

// TestControlCharactersInNamesAreEscaped: a file name or line holding
// terminal escapes is printed escaped in a message.
func TestControlCharactersInNamesAreEscaped(t *testing.T) {
	b := newBench()
	expectFail(t, b.Run(Tools()["paste"], "", "/a\x1b[2Jb"), 1, `paste: '/a'$'\033''[2Jb': No such file or directory`+"\n")
	expectFail(t, b.Run(Tools()["sort"], "b\n\x1b]0;x\x07\n", "-c"), 1, `sort: -:2: disorder: $'\033'']0;x'$'\a'`+"\n")
	expectFail(t, b.Run(Tools()["split"], "", "--additional-suffix=\x1b/", "-"), 2,
		"split: invalid suffix $'\\033''/', contains directory separator\nTry 'split --help' for more information.\n")
}
