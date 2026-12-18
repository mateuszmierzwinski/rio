package fileops

import (
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestDDStdinToStdout(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(ddTool{}, "hello world", "bs=4")
	want(t, r, 0, "hello world", "2+1 records in\n2+1 records out\n11 bytes copied, 0 s, Infinity B/s\n")
}

func TestDDSummaryFormats(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(ddTool{}, strings.Repeat("x", 1024), "status=noxfer")
	want(t, r, 0, strings.Repeat("x", 1024), "2+0 records in\n2+0 records out\n")
	r = b.Run(ddTool{}, "", "status=none")
	want(t, r, 0, "", "")
	r = b.Run(ddTool{}, "x", "status=progress")
	want(t, r, 0, "x", "0+1 records in\n0+1 records out\n1 byte copied, 0 s, Infinity B/s\n")
	if got := ddBytes(1048576); got != "1048576 bytes (1.0 MB, 1.0 MiB)" {
		t.Fatal(got)
	}
	if got := ddBytes(1000); got != "1000 bytes (1.0 kB)" {
		t.Fatal(got)
	}
	if got := ddRate(1048576, 0.5); got != "2.1 MB/s" {
		t.Fatal(got)
	}
}

func TestDDTimingUsesTheClock(t *testing.T) {
	b := coretest.NewBench()
	env := envOf(b)
	var errOut strings.Builder
	env.Stderr = &errOut
	env.Stdin = strings.NewReader(strings.Repeat("y", 2000))
	env.Sys = tickingSys{Sys: b.Sys, step: 250 * time.Millisecond}
	if (ddTool{}).Run(t.Context(), env, []string{"bs=1000"}) != 0 {
		t.Fatal("status")
	}
	if !strings.HasSuffix(errOut.String(), "2000 bytes (2.0 kB, 2.0 KiB) copied, 0.25 s, 8.0 kB/s\n") {
		t.Fatalf("%q", errOut.String())
	}
}

func TestDDFilesCountSkipAndConversions(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/in", "abcdefghij", 0o644)
	wantStatus(t, b.Run(ddTool{}, "", "if=/in", "of=/out", "bs=2", "skip=1", "count=3", "conv=ucase"), 0)
	if b.FS.Content("/out") != "CDEFGH" {
		t.Fatalf("%q", b.FS.Content("/out"))
	}
	wantStatus(t, b.Run(ddTool{}, "", "if=/in", "of=/sync", "bs=4", "conv=sync,lcase"), 0)
	if b.FS.Content("/sync") != "abcdefghij\x00\x00" {
		t.Fatalf("%q", b.FS.Content("/sync"))
	}
	r := b.Run(ddTool{}, "", "if=/in", "ibs=3", "obs=4")
	want(t, r, 0, "abcdefghij", "3+1 records in\n2+1 records out\n10 bytes copied, 0 s, Infinity B/s\n")
}

func TestDDSeek(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/out", "0123456789", 0o644)
	wantStatus(t, b.Run(ddTool{}, "AB", "of=/out", "bs=1", "seek=3"), 0)
	if b.FS.Content("/out") != "012AB" {
		t.Fatalf("seek truncates after the data: %q", b.FS.Content("/out"))
	}
	b.FS.WriteFile("/out", "0123456789", 0o644)
	wantStatus(t, b.Run(ddTool{}, "AB", "of=/out", "bs=1", "seek=3", "conv=notrunc"), 0)
	if b.FS.Content("/out") != "012AB56789" {
		t.Fatalf("notrunc keeps the tail: %q", b.FS.Content("/out"))
	}
	wantStatus(t, b.Run(ddTool{}, "Z", "of=/new", "bs=1", "seek=2"), 0)
	if b.FS.Content("/new") != "\x00\x00Z" {
		t.Fatalf("a seek past the end is zero-filled: %q", b.FS.Content("/new"))
	}
}

func TestDDSkipPastTheEnd(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(ddTool{}, "ab", "skip=1", "status=noxfer")
	want(t, r, 0, "", "dd: 'standard input': cannot skip to specified offset\n0+0 records in\n0+0 records out\n")
}

func TestDDOperandErrors(t *testing.T) {
	b := coretest.NewBench()
	cases := map[string]string{
		"bogus=1":          "dd: unrecognized operand 'bogus=1'",
		"bs":               "dd: unrecognized operand 'bs'",
		"bs=0":             "dd: invalid number: '0'",
		"count=x":          "dd: invalid number: 'x'",
		"conv=swab":        "dd: invalid conversion: 'swab'",
		"conv=ucase,lcase": "dd: cannot combine lcase and ucase",
		"status=loud":      "dd: invalid status level: 'loud'",
	}
	for arg, msg := range cases {
		want(t, b.Run(ddTool{}, "", arg), 1, "", msg+"\nTry 'dd --help' for more information.\n")
	}
	want(t, b.Run(ddTool{}, "", "if=/none"), 1, "", "dd: failed to open '/none': No such file or directory\n")
	want(t, b.Run(ddTool{}, "", "of=/no/dir/f"), 1, "", "dd: failed to open '/no/dir/f': No such file or directory\n")
}

func TestDDNoErrorRidesOverReadErrors(t *testing.T) {
	b := coretest.NewBench()
	env := envOf(b)
	var out, errOut strings.Builder
	env.Stdout, env.Stderr = &out, &errOut
	env.Stdin = &flakyReader{data: "abc", failures: 2}
	if (ddTool{}).Run(t.Context(), env, []string{"conv=noerror", "status=none"}) != 1 || out.String() != "abc" {
		t.Fatalf("%q %q", out.String(), errOut.String())
	}
	env.Stdin = &flakyReader{data: "abc", failures: 1}
	out.Reset()
	if (ddTool{}).Run(t.Context(), env, []string{"status=none"}) != 1 || out.String() != "" {
		t.Fatal("without noerror a read error stops the copy")
	}
	env.Stdin = &flakyReader{data: "abc", failures: maxReadErrors * 2}
	if (ddTool{}).Run(t.Context(), env, []string{"conv=noerror", "status=none"}) != 1 {
		t.Fatal("endless errors")
	}
}

func TestDDCanceled(t *testing.T) {
	b := coretest.NewBench()
	env := envOf(b)
	if (ddTool{}).Run(canceled(), env, nil) != 1 {
		t.Fatal("a canceled dd succeeded")
	}
}

func BenchmarkDD(b *testing.B) {
	bench := coretest.NewBench()
	data := strings.Repeat("x", 64<<10)
	for b.Loop() {
		bench.Run(ddTool{}, data, "bs=4K", "status=none")
	}
}
