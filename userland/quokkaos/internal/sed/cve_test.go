package sed

import (
	"context"
	"io/fs"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// runWithContext runs sed under ctx, which Bench.Run cannot take.
func runWithContext(ctx context.Context, b *coretest.Bench, stdin string, args ...string) (int, string) {
	var out, errOut strings.Builder
	env := &coreutils.Env{Stdin: strings.NewReader(stdin), Stdout: &out, Stderr: &errOut, FS: b.FS, Sys: b.Sys}
	return sedTool{}.Run(ctx, env, args), errOut.String()
}

// An endless branch loop that reads no input (GNU loops for ever) stops
// when its context is cancelled.
func TestEndlessBranchLoopIsCancellable(t *testing.T) {
	for _, script := range []string{":a;ba", ":a;s/x*//;ta", "b;:a;ba", ":a\n{\nba\n}"} {
		ctx, cancel := context.WithTimeout(context.Background(), 50*time.Millisecond)
		start := time.Now()
		status, errOut := runWithContext(ctx, coretest.NewBench(), "line\n", script)
		cancel()
		if script == "b;:a;ba" {
			if status != 0 {
				t.Errorf("%q never reaches the loop: %d", script, status)
			}
			continue
		}
		if status != 1 || !strings.Contains(errOut, "deadline exceeded") || time.Since(start) > 5*time.Second {
			t.Errorf("%q: status %d err %q after %v", script, status, errOut, time.Since(start))
		}
	}
}

// A context already cancelled stops sed before the first line.
func TestCancelledBeforeInput(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if status, _ := runWithContext(ctx, coretest.NewBench(), strings.Repeat("x\n", 1000), "p"); status != 1 {
		t.Errorf("status %d", status)
	}
}

// Deep { nesting is bounded, refused cleanly beyond the limit.
func TestDeepNestingBounded(t *testing.T) {
	ok := strings.Repeat("{", maxBlockDepth) + "p" + strings.Repeat("}", maxBlockDepth)
	if r := coretest.NewBench().Run(sedTool{}, "a\n", "-n", ok); r.Out != "a\n" || r.Status != 0 {
		t.Errorf("at the limit: %q %d %q", r.Out, r.Status, r.Err)
	}
	for _, n := range []int{maxBlockDepth + 1, 100000} {
		deep := strings.Repeat("{", n) + "p" + strings.Repeat("}", n)
		r := coretest.NewBench().Run(sedTool{}, "a\n", deep)
		if r.Status != 1 || !strings.Contains(r.Err, msgTooDeep) {
			t.Errorf("%d deep: %d %q", n, r.Status, r.Err)
		}
	}
}

// w writes exactly the file named, the whole rest of the line, and nothing
// else: a ; or } in it is part of the name, not another command.
func TestWriteOnlyWhereAsked(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/data")
	r := b.Run(sedTool{}, "a\n", "-n", "w /data/out;p }\n")
	if r.Status != 0 || r.Out != "" {
		t.Fatalf("%d %q %q", r.Status, r.Out, r.Err)
	}
	entries, _ := b.FS.ReadDir("/data")
	if len(entries) != 1 || entries[0].Name() != "out;p }" || b.FS.Content("/data/out;p }") != "a\n" {
		t.Errorf("wrote %v", entries)
	}
	if got, _ := b.FS.ReadDir("/tmp"); len(got) != 0 {
		t.Errorf("/tmp gained %d entries", len(got))
	}
}

// A file name's control characters and ../ are taken as written: sed
// writes the path given, never a rewritten one, and nothing when refused.
func TestWritePathTakenLiterally(t *testing.T) {
	b := coretest.NewBench()
	b.FS.MkdirAll("/a/b")
	r := b.Run(sedTool{}, "x\n", "-n", "w /a/b/../evil\x1b[31m")
	if r.Status != 0 || b.FS.Content("/a/evil\x1b[31m") != "x\n" || b.FS.Exists("/a/b/evil") {
		t.Errorf("%d %q", r.Status, r.Err)
	}
	r = b.Run(sedTool{}, "x\n", "--sandbox", "w /a/sandboxed")
	if r.Status != 1 || b.FS.Exists("/a/sandboxed") {
		t.Errorf("--sandbox wrote: %d", r.Status)
	}
}

// -i never writes through a symlink in place of the file: GNU replaces the
// link with a regular file and leaves its target alone, unless
// --follow-symlinks.
func TestInPlaceDoesNotWriteThroughSymlink(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/secret", "root:x\n", 0o600)
	b.FS.MkdirAll("/home/u")
	if err := b.FS.Symlink("/etc/secret", "/home/u/notes"); err != nil {
		t.Fatal(err)
	}
	r := b.Run(sedTool{}, "", "-i", "s/root/pwned/", "/home/u/notes")
	if r.Status != 0 {
		t.Fatalf("%d %q", r.Status, r.Err)
	}
	expectFile(t, b, "/etc/secret", "root:x\n")
	fi, err := b.FS.Lstat("/home/u/notes")
	if err != nil || fi.Mode()&fs.ModeSymlink != 0 || b.FS.Content("/home/u/notes") != "pwned:x\n" {
		t.Errorf("link not replaced by a regular file: %v %v", fi, err)
	}
}

// With --follow-symlinks the target is edited and the link kept.
func TestInPlaceFollowSymlinks(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/w/real", "a\n", 0o644)
	_ = b.FS.Symlink("real", "/w/link")
	_ = b.FS.Symlink("link", "/w/link2")
	if r := b.Run(sedTool{}, "", "-i", "--follow-symlinks", "s/a/b/", "/w/link2"); r.Status != 0 {
		t.Fatalf("%d %q", r.Status, r.Err)
	}
	expectFile(t, b, "/w/real", "b\n")
	if fi, _ := b.FS.Lstat("/w/link2"); fi.Mode()&fs.ModeSymlink == 0 {
		t.Error("link replaced")
	}
	_ = b.FS.Symlink("loop2", "/w/loop1")
	_ = b.FS.Symlink("loop1", "/w/loop2")
	if r := b.Run(sedTool{}, "", "-i", "--follow-symlinks", "p", "/w/loop1"); r.Status != 4 {
		t.Errorf("link loop: %d %q", r.Status, r.Err)
	}
}

// -i's backup through a planted symlink does not write the link's target.
func TestInPlaceBackupDoesNotFollowPlantedLink(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/w/f", "data\n", 0o644)
	b.FS.WriteFile("/etc/passwd", "root\n", 0o644)
	_ = b.FS.Symlink("/etc/passwd", "/w/f.bak")
	if r := b.Run(sedTool{}, "", "-i.bak", "s/data/new/", "/w/f"); r.Status != 0 {
		t.Fatalf("%d %q", r.Status, r.Err)
	}
	expectFile(t, b, "/etc/passwd", "root\n")
	expectFile(t, b, "/w/f.bak", "data\n")
	expectFile(t, b, "/w/f", "new\n")
}

// A malformed script gives status 1 and a message, never a panic.
func TestMalformedScriptsRefusedCleanly(t *testing.T) {
	scripts := []string{
		"s/a/b", "s", "s/", "s/a/", "s\\a\\b\\", "y/a", "y/abc/d/", "k", "b nowhere", "t x", "}", "{", "{{}",
		"/unterminated", "\\", "\\x", "1,", "1,2,3p", "0~", "$$p", "a", "s/[/x/", "s/a/\\9/",
		"s/x/y/w", "r", "1!!p", "s/a/b/gg",
		"q abc", ":", "1:a", "s/a/b/;}", "-", "\x00", "s/\\(/x/", "y/a\\/b/", "s/a\\/b",
	}
	for _, s := range scripts {
		r := coretest.NewBench().Run(sedTool{}, "a\n", s)
		if r.Status != 1 || !strings.HasPrefix(r.Err, "sed: ") {
			t.Errorf("%q: status %d err %q", s, r.Status, r.Err)
		}
	}
}

// Regexes run in linear time: a pattern that backtracks exponentially in
// a backtracking engine finishes at once.
func TestNoCatastrophicBacktracking(t *testing.T) {
	line := strings.Repeat("a", 50000) + "\n"
	start := time.Now()
	r := coretest.NewBench().Run(sedTool{}, line, "-E", "-n", "/^(a|aa)*(a*)*b$/p;s/(a*)*$/x/p")
	if r.Status != 0 || r.Out != "x\n" || time.Since(start) > 10*time.Second {
		t.Errorf("%d %q after %v", r.Status, r.Out[:min(len(r.Out), 20)], time.Since(start))
	}
}

// Many lines stream through without the pattern space growing.
func TestLargeInputStreams(t *testing.T) {
	in := strings.Repeat("abc\n", 200000)
	r := coretest.NewBench().Run(sedTool{}, in, "-n", "$=")
	if r.Out != "200000\n" {
		t.Errorf("%q", r.Out)
	}
}

// FuzzParse checks that no script makes the parser or a short run panic.
func FuzzParse(f *testing.F) {
	for _, s := range []string{"s/a/b/g", ":a;N;$!ba", "1~2{p;d}", "y/ab/cd/", "a\\\nx", "0,/x/I!s//\\U&/2w /dev/stdout"} {
		f.Add(s)
	}
	f.Fuzz(func(t *testing.T, script string) {
		ctx, cancel := context.WithTimeout(context.Background(), 100*time.Millisecond)
		defer cancel()
		b := coretest.NewBench()
		_, _ = runWithContext(ctx, b, "a\nb\n", "--sandbox", script)
	})
}

// Numbers too large for an int saturate rather than wrap or panic.
func TestHugeNumbersAccepted(t *testing.T) {
	for _, s := range []string{"s/a/b/99999999999999999999", "l 99999999999999999999999", "99999999999999999999999p"} {
		if r := coretest.NewBench().Run(sedTool{}, "a\n", "-n", s); r.Status != 0 {
			t.Errorf("%q: %d %q", s, r.Status, r.Err)
		}
	}
}

// A script that doubles its pattern and hold spaces on every command stops
// at maxSpace instead of exhausting memory between context checks.
func TestDoublingSpacesBounded(t *testing.T) {
	defer func(limit int) { maxSpace = limit }(maxSpace)
	maxSpace = 1 << 20
	for _, script := range []string{":a;H;G;ba", ":a;s/.*/&&/;ta", ":a;G;h;ba"} {
		r := coretest.NewBench().Run(sedTool{}, "seed\n", script)
		if r.Status != 1 || !strings.Contains(r.Err, "memory exhausted") {
			t.Errorf("%q: %d %q", script, r.Status, r.Err)
		}
	}
}
