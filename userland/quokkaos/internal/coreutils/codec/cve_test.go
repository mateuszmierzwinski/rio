package codec

import (
	"context"
	"io"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// endlessReader is standard input that never ends: zeros (or the byte
// given), cancelling its context after a number of reads so a command that
// ignored the context would never return.
type endlessReader struct {
	b      byte
	reads  int
	cancel context.CancelFunc
}

// Read fills p, and cancels after 200 reads.
func (r *endlessReader) Read(p []byte) (int, error) {
	if r.reads++; r.reads == 200 {
		r.cancel()
	}
	for i := range p {
		p[i] = r.b
	}
	return len(p), nil
}

// countingWriter keeps only the size of what is written to it.
type countingWriter struct{ n int }

// Write counts p.
func (w *countingWriter) Write(p []byte) (int, error) {
	w.n += len(p)
	return len(p), nil
}

// runEndless runs a command on an endless standard input and reports its
// status, failing the test if it does not stop within ten seconds.
func runEndless(t *testing.T, tool coreutils.Tool, b byte, args ...string) int {
	t.Helper()
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	env := &coreutils.Env{Stdin: &endlessReader{b: b, cancel: cancel}, Stdout: &countingWriter{},
		Stderr: io.Discard, FS: coretest.NewMemFS(), Sys: coretest.NewSys()}
	done := make(chan int, 1) // buffered: the goroutine may finish after the test gave up
	go func() { done <- tool.Run(ctx, env, args) }()
	select {
	case st := <-done:
		return st
	case <-time.After(10 * time.Second):
		t.Fatalf("%v did not stop when its context ended", args)
	}
	return 0
}

func TestCVEEndlessStdinStopsOnCancel(t *testing.T) {
	cases := map[string][]string{"base64": nil, "base32": {"-d"}, "md5sum": nil, "sha512sum": nil,
		"cksum": nil, "sum": {"-s"}, "od": {"-t", "x1"}}
	for name, args := range cases {
		if st := runEndless(t, Tools()[name], 'A', args...); st == 0 {
			t.Errorf("%s: status 0 on a cancelled endless input", name)
		}
	}
	if st := runEndless(t, Tools()["base64"], 'A', "-d"); st == 0 {
		t.Error("base64 -d: status 0 on a cancelled endless input")
	}
}

func TestCVEHugeRepeatedInputStaysSmall(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(Tools()["od"], strings.Repeat("\x00", 8<<20))
	if r.Out != "0000000 000000 000000 000000 000000 000000 000000 000000 000000\n*\n40000000\n" {
		t.Errorf("8 MiB of zeros: %q", r.Out)
	}
}

func TestCVEOdHostileArguments(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "abc", 0o644)
	hostile := [][]string{
		{"-w99999999999"}, {"--width=99999999999"}, {"-w2000000"}, {"-w-1"}, {"-j", "18446744073709551615k"}, {"-N", "-5"},
		{"-t", "x9999999999999999999999"}, {"-t", "d0"}, {"-t", "zzz"}, {"-t", "a8"}, {"-A", "dd"}, {"-A", ""},
		{"-t", ""}, {"-j", "0x"}, {"-N", "1Q"},
	}
	for _, args := range hostile {
		r := b.Run(Tools()["od"], "", append(args, "/f")...)
		if r.Status == 0 || r.Err == "" || r.Out != "" {
			t.Errorf("od %v: %+v", args, r)
		}
	}
	if r := b.Run(Tools()["od"], "abc", "-j", "9223372036854775807"); r.Status != 1 {
		t.Errorf("huge skip: %+v", r)
	}
}

func TestCVECheckListCannotForgeResults(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/evil\n/etc/passwd: OK", "x", 0o644)
	list := `\9dd4e461268c8034f5c8564e155c67a6  /evil\n/etc/passwd: OK` + "\n"
	r := b.Run(Tools()["md5sum"], list, "-c")
	if r.Out != `\/evil\n/etc/passwd: OK: OK`+"\n" || strings.Count(r.Out, "\n") != 1 {
		t.Errorf("newline in a name forged a line: %q", r.Out)
	}
	if r := b.Run(Tools()["md5sum"], "", "/evil\n/etc/passwd: OK"); strings.Count(r.Out, "\n") != 1 {
		t.Errorf("print mode: %q", r.Out)
	}
}

func TestCVEMalformedEncodedInput(t *testing.T) {
	b := coretest.NewBench()
	for _, in := range []string{"====", "=", "A", "AB=C", "\x00\xff", strings.Repeat("=", 4096), "YQ=\n=YQ"} {
		for _, name := range []string{"base64", "base32"} {
			r := b.Run(Tools()[name], in, "-d")
			if r.Status == 0 && in != "" {
				continue // some, such as unpadded tails, are valid
			}
			if r.Status != 1 || r.Err != name+": invalid input\n" {
				t.Errorf("%s -d %q: %+v", name, in, r)
			}
		}
	}
}

func TestCVEControlCharactersInNames(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/a\x1b[2Jb", "x", 0o644)
	if r := b.Run(Tools()["cksum"], "", "/a\x1b[2Jb"); r.Status != 0 || strings.Count(r.Out, "\n") != 1 {
		t.Errorf("cksum: %+v", r)
	}
	b.FS.WriteFile("/c\rd", "x", 0o644)
	if r := b.Run(Tools()["sha256sum"], "", "/c\rd"); !strings.HasPrefix(r.Out, `\`) || strings.Contains(r.Out, "\r") {
		t.Errorf("carriage return not escaped: %q", r.Out)
	}
}
