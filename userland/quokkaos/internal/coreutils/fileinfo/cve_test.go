package fileinfo

import (
	"bytes"
	"crypto/rand"
	"io/fs"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// loopBench is /loop/a/back, a link back to /loop, and /x <-> /y, two
// links pointing at each other, and /self pointing at itself.
func loopBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/loop/a/file", "data", 0o644)
	_ = b.FS.Symlink("/loop", "/loop/a/back")
	_ = b.FS.Symlink("/y", "/x")
	_ = b.FS.Symlink("/x", "/y")
	_ = b.FS.Symlink("self", "/self")
	return b
}

// A directory link loop under ls -RL is listed once and refused when met
// again (GNU's "not listing already-listed directory"), not followed for ever.
func TestCVELsRecursiveLinkLoopIsBounded(t *testing.T) {
	b := loopBench()
	r := run(b, "ls", "-RL", "/loop")
	if r.Status != 1 || !strings.Contains(r.Err, errAlreadyListed.Error()) {
		t.Fatalf("%+v", r)
	}
	if strings.Count(r.Out, "file") != 1 {
		t.Fatalf("listed more than once:\n%s", r.Out)
	}
	expect(t, run(b, "ls", "-R", "/loop"), 0, "/loop:\na\n\n/loop/a:\nback\nfile\n")
}

// du -L through a loop counts each directory once and ends.
func TestCVEDuLinkLoopIsBounded(t *testing.T) {
	b := loopBench()
	r := run(b, "du", "-L", "/loop")
	expect(t, r, 0, "1\t/loop/a\n1\t/loop\n")
	expect(t, run(b, "du", "-aL", "/x"), 0, "1\t/x\n") // the cycle cannot be followed: the link itself
}

// realpath and readlink -f end a link cycle with ELOOP, quickly.
func TestCVERealpathLinkCycleIsELOOP(t *testing.T) {
	b := loopBench()
	for _, p := range []string{"/x", "/self", "/x/deeper/still"} {
		r := run(b, "realpath", p)
		if r.Status != 1 || !strings.Contains(r.Err, "Too many levels of symbolic links") {
			t.Errorf("%s: %+v", p, r)
		}
		if r := run(b, "readlink", "-f", p); r.Status != 1 || r.Out != "" {
			t.Errorf("readlink -f %s: %+v", p, r)
		}
	}
	expect(t, run(b, "realpath", "-m", "/loop/a/back/a/back/a/file"), 0, "/loop/a/file\n")
}

// A chain of links longer than the hop limit is refused; one within it
// resolves.
func TestCVERealpathLongLinkChain(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/end", "", 0o644)
	prev := "/end"
	for i := 0; i < maxLinkHops+5; i++ {
		name := "/l" + strings.Repeat("x", i)
		_ = b.FS.Symlink(prev, name)
		prev = name
	}
	expect(t, run(b, "realpath", "/l"+strings.Repeat("x", maxLinkHops-1)), 0, "/end\n")
	if r := run(b, "realpath", prev); r.Status != 1 {
		t.Fatalf("%+v", r)
	}
}

// evilBench is a directory holding names that would move a terminal's
// cursor, change its colours or forge a line of output.
func evilBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/evil/a\nfake-entry", "", 0o644)
	b.FS.WriteFile("/evil/\x1b[2J\x1b]0;pwned\x07", "", 0o644)
	_ = b.FS.Symlink("\x1b[31mred", "/evil/link")
	return b
}

// On a terminal no control character of a name reaches it: each is '?',
// in every format, the link target, a -R heading and an error included.
func TestCVELsControlCharactersHiddenOnATerminal(t *testing.T) {
	b := evilBench()
	b.Sys.TTY = "/dev/pts/0"
	for _, args := range [][]string{{"/evil"}, {"-1", "/evil"}, {"-l", "/evil"}, {"-m", "/evil"}, {"-x", "/evil"},
		{"-R", "/evil"}, {"-R", "/evil/"}} {
		r := run(b, "ls", args...)
		if strings.ContainsAny(r.Out, "\x1b\x07") {
			t.Errorf("%v: control characters reached the terminal: %q", args, r.Out)
		}
	}
	expect(t, run(b, "ls", "-1", "/evil"), 0, "?[2J?]0;pwned?\na?fake-entry\nlink\n")
	if r := run(b, "ls", "-l", "/evil/link"); !strings.HasSuffix(r.Out, "/evil/link -> ?[31mred\n") {
		t.Errorf("%q", r.Out)
	}
	if r := run(b, "ls", "/evil/\x1b[1m"); strings.Contains(r.Err, "\x1b") {
		t.Errorf("error message: %q", r.Err)
	}
}

// Off a terminal ls prints names as they are, as GNU does; -q and -b make
// them safe there too, and -b keeps them unambiguous.
func TestCVELsControlCharactersOffATerminal(t *testing.T) {
	b := evilBench()
	expect(t, run(b, "ls", "/evil"), 0, "\x1b[2J\x1b]0;pwned\x07\na\nfake-entry\nlink\n")
	expect(t, run(b, "ls", "-q", "/evil"), 0, "?[2J?]0;pwned?\na?fake-entry\nlink\n")
	expect(t, run(b, "ls", "-b", "/evil"), 0, "\\033[2J\\033]0;pwned\\a\na\\nfake-entry\nlink\n")
}

// stat's %N quotes a name with control characters for a shell; the name
// cannot forge output.
func TestCVEStatQuotesControlCharacters(t *testing.T) {
	b := evilBench()
	expect(t, run(b, "stat", "-c", "%N", "/evil/a\nfake-entry"), 0, "'/evil/a'$'\\n''fake-entry'\n")
}

// mktemp's names are unpredictable: drawn from crypto/rand, all different
// over many runs, and spread over the whole alphabet in each position.
func TestCVEMktempNamesAreUnpredictable(t *testing.T) {
	b := coretest.NewBench()
	tool := mktempTool{random: rand.Reader}
	seen := map[string]bool{}
	perPosition := make([]map[byte]bool, 10)
	for i := range perPosition {
		perPosition[i] = map[byte]bool{}
	}
	for i := 0; i < 500; i++ {
		r := tool.run(b, "-u", "/tmp/tmp.XXXXXXXXXX")
		name := strings.TrimPrefix(strings.TrimSuffix(r.Out, "\n"), "/tmp/tmp.")
		if r.Status != 0 || len(name) != 10 || seen[name] || strings.Trim(name, nameChars) != "" {
			t.Fatalf("%d: %+v", i, r)
		}
		seen[name] = true
		for p := range name {
			perPosition[p][name[p]] = true
		}
	}
	for p, chars := range perPosition {
		if len(chars) < 40 {
			t.Errorf("position %d used only %d characters in 500 names", p, len(chars))
		}
	}
	if (Tools()["mktemp"].(mktempTool)).random != rand.Reader {
		t.Error("the installed mktemp does not draw from crypto/rand")
	}
}

// A name already taken — a planted link to a file the attacker wants
// written, or a planted file — is never opened: O_EXCL refuses it, another
// name is drawn, and after a bounded number of draws mktemp gives up.
func TestCVEMktempRefusesExistingNames(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/shadow", "root:secret", 0o600)
	_ = b.FS.Symlink("/etc/shadow", "/tmp/aAAA")
	b.FS.WriteFile("/tmp/bAAA", "keep", 0o644)
	for _, tpl := range []string{"/tmp/aXXX", "/tmp/bXXX"} {
		r := zeroSource().run(b, tpl)
		if r.Status != 1 || !strings.Contains(r.Err, "File exists") {
			t.Errorf("%s: %+v", tpl, r)
		}
		if r := zeroSource().run(b, "-d", tpl); r.Status != 1 {
			t.Errorf("-d %s: %+v", tpl, r)
		}
	}
	info, _ := b.FS.Lstat("/tmp/aAAA")
	if info.Mode()&fs.ModeSymlink == 0 || b.FS.Content("/etc/shadow") != "root:secret" || b.FS.Content("/tmp/bAAA") != "keep" {
		t.Fatal("an existing name was written through")
	}
}

// zeroSource is mktemp drawing only zero bytes (every name all A's), with
// enough of them for every attempt.
func zeroSource() mktempTool {
	return mktempTool{random: bytes.NewReader(make([]byte, (mktempAttempts+1)*16))}
}

// A hostile stat format — a vast width, an unterminated directive, every
// letter — is rendered without a panic and with bounded output.
func TestCVEStatHostileFormats(t *testing.T) {
	b := statBench()
	var all strings.Builder
	for c := byte(' '); c < 127; c++ {
		all.WriteString("%" + string(c) + "%H" + string(c) + "%L" + string(c))
	}
	for _, f := range []string{"%99999999999999999999999s", "%.99999999999999999999A", "%", "%-", "%H", all.String()} {
		if r := run(b, "stat", "--printf", f, "/f"); r.Status != 0 || len(r.Out) > 2<<20 {
			t.Errorf("%q: status %d, %d bytes", f, r.Status, len(r.Out))
		}
	}
}

// A malformed mount table is read without a panic.
func TestCVEDfMalformedMountTable(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/proc/mounts", "\x00\n\\\\\\ \\0 \\777 x\nonly two\n/dev/a / xfs\n", 0o444)
	if r := run(b, "df"); r.Status != 0 || !strings.Contains(r.Out, "/dev/a") {
		t.Fatalf("%+v", r)
	}
}
