package sysinfo

import (
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// Hostile-input checks: each is how a command of this class has been
// abused elsewhere (execvp's empty-PATH lookup, kill -1 by a typo, expr's
// unbounded recursion and integer overflow, getdate's lenient parsing).

func TestCVEEnvIgnoresEmptyAndRelativePathElements(t *testing.T) {
	for _, path := range []string{"", ":/usr/bin", "/usr/bin:", "/usr/bin::/sbin", ".:/usr/bin", "tmp:/usr/bin"} {
		b := coretest.NewBench()
		b.FS.WriteFile("/evil", "#!", 0o755)
		b.FS.WriteFile("/tmp/evil", "#!", 0o755)
		r := b.Run(envTool{}, "", "PATH="+path, "evil")
		if r.Status != statusNotFound || len(b.Sys.Execed) != 0 {
			t.Errorf("PATH=%q ran %q (status %d)", path, b.Sys.Execed, r.Status)
		}
	}
}

func TestCVENohupIgnoresEmptyPathElements(t *testing.T) {
	b := coretest.NewBench()
	b.Environ = []string{"PATH=:/usr/bin"}
	b.FS.WriteFile("/evil", "#!", 0o755)
	if r := b.Run(nohupTool{}, "", "evil"); r.Status != statusNotFound || len(b.Sys.Execed) != 0 {
		t.Errorf("ran %q (status %d)", b.Sys.Execed, r.Status)
	}
}

func TestCVEKillRefusesEveryProcessWithoutDashDash(t *testing.T) {
	b := coretest.NewBench()
	for _, args := range [][]string{{"0"}, {"-1"}, {"-9", "-1"}, {"-s", "KILL", "-1"}, {"-KILL", "0"}, {"1", "0"}} {
		r := b.Run(killTool{}, "", args...)
		if r.Status == 0 {
			t.Errorf("kill %q succeeded", args)
		}
	}
	for _, k := range b.Sys.Killed {
		if strings.HasPrefix(k, "0 ") || strings.HasPrefix(k, "-1 ") {
			t.Errorf("signalled %q", k)
		}
	}
	expect(t, b.Run(killTool{}, "", "-9", "--", "-1"), "", "", 0)
	expect(t, b.Run(killTool{}, "", "--", "0"), "", "", 0)
	if n := len(b.Sys.Killed); n < 2 || b.Sys.Killed[n-2] != "-1 killed" || b.Sys.Killed[n-1] != "0 terminated" {
		t.Errorf("after --: %q", b.Sys.Killed)
	}
}

func TestCVEExprDeepNestingIsRefusedNotAPanic(t *testing.T) {
	b := coretest.NewBench()
	const depth = 200_000
	parens := make([]string, 0, 2*depth+1)
	for range depth {
		parens = append(parens, "(")
	}
	parens = append(parens, "1")
	for range depth {
		parens = append(parens, ")")
	}
	if r := b.Run(exprTool{}, "", parens...); r.Status != 3 || r.Err != "expr: expression nested too deeply\n" {
		t.Errorf("deep parentheses: %d %q", r.Status, r.Err)
	}
	lengths := append(strings.Fields(strings.Repeat("length ", depth)), "x")
	if r := b.Run(exprTool{}, "", lengths...); r.Status != 3 {
		t.Errorf("deep keywords: %d %q", r.Status, r.Err)
	}
	unclosed := strings.Fields(strings.Repeat("( ", depth))
	if r := b.Run(exprTool{}, "", unclosed...); r.Status < 2 {
		t.Errorf("unclosed: %d", r.Status)
	}
}

func TestCVEExprHugeNumbersAreExact(t *testing.T) {
	b := coretest.NewBench()
	huge := "9" + strings.Repeat("0", 20_000)
	r := b.Run(exprTool{}, "", huge, "*", huge, "/", huge)
	if r.Status != 0 || strings.TrimSpace(r.Out) != huge {
		t.Errorf("huge arithmetic: status %d, %d bytes", r.Status, len(r.Out))
	}
	for _, args := range [][]string{{"9223372036854775807", "+", "1"}, {"-9223372036854775808", "/", "-1"},
		{"-9223372036854775808", "%", "-1"}, {huge, "%", "0"}, {huge, "<", "-" + huge}} {
		r := b.Run(exprTool{}, "", args...)
		if r.Status > 2 {
			t.Errorf("expr %.30q: status %d %q", args, r.Status, r.Err)
		}
	}
	expect(t, b.Run(exprTool{}, "", "9223372036854775807", "+", "1"), "9223372036854775808\n", "", 0)
}

func TestCVEExprHostilePatterns(t *testing.T) {
	b := coretest.NewBench()
	long := strings.Repeat("a", 100_000)
	for _, re := range []string{`\(a*\)*b`, `\(\(a*\)*\)*$`, `\(a\)\1`, "[[:bogus:]]", `a\{99999\}`} {
		r := b.Run(exprTool{}, "", long, ":", re)
		if r.Status > 2 {
			t.Errorf("%q: status %d %q", re, r.Status, r.Err)
		}
	}
}

func TestCVEDateRefusesGarbage(t *testing.T) {
	b := coretest.NewBench()
	inputs := []string{"garbage", "@", "@--1", "@1e9", "@99999999999999999999", "2026-01-01\x00", "\x1b[31m",
		"999999999999 days", "1000001 years ago", "2026-99-99", "2026-01-01 99:99", strings.Repeat("next ", 10_000),
		strings.Repeat("9", 100_000), "-1-1-1", "10:00:00+99:99", "today; rm -rf /"}
	for _, in := range inputs {
		r := b.Run(dateTool{}, "", "-d", in)
		if r.Status != 1 || !strings.HasPrefix(r.Err, "date: invalid date ") || r.Out != "" {
			t.Errorf("date -d %.40q: status %d out %q err %.60q", in, r.Status, r.Out, r.Err)
		}
	}
	if !b.Sys.SetAt.IsZero() {
		t.Error("the clock was set")
	}
}

func TestCVEDateSetRefusesGarbage(t *testing.T) {
	b := coretest.NewBench()
	for _, args := range [][]string{{"-s", "garbage"}, {"99999999"}, {"0230000099.99"}, {"12251030" + strings.Repeat("9", 50)}} {
		if r := b.Run(dateTool{}, "", args...); r.Status == 0 {
			t.Errorf("date %.40q accepted", args)
		}
	}
	if !b.Sys.SetAt.IsZero() {
		t.Errorf("the clock was set to %v", b.Sys.SetAt)
	}
}

func TestCVEHostileWidthsAndSizes(t *testing.T) {
	b := coretest.NewBench()
	if r := b.Run(printfTool{}, "", "%999999999999d", "1"); len(r.Out) > 1<<17 {
		t.Errorf("printf width not bounded: %d bytes", len(r.Out))
	}
	if r := b.Run(dateTool{}, "", "+%999999999999Y"); len(r.Out) > 1<<12 {
		t.Errorf("date width not bounded: %d bytes", len(r.Out))
	}
	if r := b.Run(sleepTool{}, "", "1e308d", "1e308d"); r.Status != 0 || b.Sys.Slept <= 0 {
		t.Errorf("sleep overflow: %d %v", r.Status, b.Sys.Slept)
	}
	if r := b.Run(factorTool{}, "", strings.Repeat("9", 100_000)); r.Status != 1 {
		t.Errorf("factor accepted a 100000-digit number: %d", r.Status)
	}
}

func TestCVEEchoAndPrintfControlBytes(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(echoTool{}, "", "-e", `\x`, `\0`, `\`), "\\x \x00 \\\n", "", 0)
	r := b.Run(printfTool{}, "", "%q\n", "a\x1b[2Jb\n")
	if r.Out != "$'a\\x1b[2Jb\\n'\n" {
		t.Errorf("%%q let a control byte through: %q", r.Out)
	}
}

func TestCVEFactorWorstCaseIsFast(t *testing.T) {
	b := coretest.NewBench()
	start := time.Now()
	expect(t, b.Run(factorTool{}, "", "18446743979220271189"), "18446743979220271189: 4294967279 4294967291\n", "", 0)
	if d := time.Since(start); d > 5*time.Second {
		t.Errorf("a 64-bit semiprime took %v", d)
	}
}
