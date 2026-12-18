package fileinfo

import (
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// duBench is /t holding a (1000 bytes: 2 blocks), s/b (3000: 6 blocks)
// and s/hard, a hard link to s/b.
func duBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/t/a", strings.Repeat("x", 1000), 0o644)
	b.FS.WriteFile("/t/s/b", strings.Repeat("y", 3000), 0o644)
	_ = b.FS.Link("/t/s/b", "/t/s/hard")
	return b
}

func TestDuDirectoriesInKilobytes(t *testing.T) {
	expect(t, run(duBench(), "du", "/t"), 0, "3\t/t/s\n4\t/t\n")
}

func TestDuAllSummarizeTotal(t *testing.T) {
	b := duBench()
	expect(t, run(b, "du", "-a", "/t"), 0, "1\t/t/a\n3\t/t/s/b\n3\t/t/s\n4\t/t\n")
	expect(t, run(b, "du", "-s", "/t"), 0, "4\t/t\n")
	expect(t, run(b, "du", "-sc", "/t/a", "/t/s"), 0, "1\t/t/a\n3\t/t/s\n4\ttotal\n")
	expect(t, run(b, "du", "-d", "0", "/t"), 0, "4\t/t\n")
}

func TestDuUnits(t *testing.T) {
	b := duBench()
	expect(t, run(b, "du", "-sb", "/t"), 0, "4000\t/t\n")
	expect(t, run(b, "du", "-s", "--apparent-size", "/t"), 0, "4\t/t\n")
	expect(t, run(b, "du", "-sh", "/t"), 0, "4.0K\t/t\n")
	expect(t, run(b, "du", "-sm", "/t"), 0, "1\t/t\n")
	expect(t, run(b, "du", "-sk", "/t/a"), 0, "1\t/t/a\n")
}

func TestDuLinksNotFollowedUnlessL(t *testing.T) {
	b := duBench()
	_ = b.FS.Symlink("/t", "/u")
	expect(t, run(b, "du", "-s", "/u"), 0, "1\t/u\n")
	expect(t, run(b, "du", "-sL", "/u"), 0, "4\t/u\n")
}

func TestDuDefaultsToDot(t *testing.T) {
	b := duBench()
	b.FS.Cwd = "/t/s"
	expect(t, run(b, "du"), 0, "3\t.\n")
}

func TestDuErrors(t *testing.T) {
	b := duBench()
	r := run(b, "du", "-s", "/nope", "/t")
	expect(t, r, 1, "4\t/t\n")
	if r.Err != "du: /nope: No such file or directory\n" {
		t.Fatalf("%q", r.Err)
	}
	if r := run(b, "du", "-sa", "/t"); r.Status != 2 || !strings.Contains(r.Err, "cannot both summarize") {
		t.Fatalf("%+v", r)
	}
	if r := run(b, "du", "-Z"); r.Status != 2 {
		t.Fatalf("%+v", r)
	}
}
