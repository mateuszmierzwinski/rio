package lines

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// wcBench is a bench with GNU's example files: f1 of 6 bytes, f2 of 12.
func wcBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/f1", "hello\n", 0o644)
	b.FS.WriteFile("/f2", "hello\nworld\n", 0o644)
	return b
}

func TestWcColumnWidthsAsGNU(t *testing.T) {
	b := wcBench()
	want(t, b.Run(wcTool{}, "", "-l", "/f1"), "1 /f1\n", 0)
	want(t, b.Run(wcTool{}, "", "/f1"), "1 1 6 /f1\n", 0)
	want(t, b.Run(wcTool{}, "", "-l", "/f1", "/f1"), " 1 /f1\n 1 /f1\n 2 total\n", 0)
	want(t, b.Run(wcTool{}, "", "/f1", "/f2"), " 1  1  6 /f1\n 2  2 12 /f2\n 3  3 18 total\n", 0)
	want(t, b.Run(wcTool{}, "hi\n"), "      1       1       3\n", 0)
	want(t, b.Run(wcTool{}, "hi\n", "-l"), "1\n", 0)
	want(t, b.Run(wcTool{}, "hi\n", "-lw"), "      1       1\n", 0)
	want(t, b.Run(wcTool{}, "hi\n", "-l", "-", "/f1"), "      1 -\n      1 /f1\n      2 total\n", 0)
}

func TestWcCountsEveryKind(t *testing.T) {
	want(t, run(t, "wc", "h\xc3\xa9llo  wo\trld\nx", "-lwmcL"), "      1       4      15      16      19\n", 0)
	want(t, run(t, "wc", "ab\tc\n", "--max-line-length"), "9\n", 0)
	want(t, run(t, "wc", "", "--chars"), "0\n", 0)
}

func TestWcFirstFileFailingGivesWidthOne(t *testing.T) {
	r := wcBench().Run(wcTool{}, "", "/nofile", "/f1")
	want(t, r, "1 1 6 /f1\n1 1 6 total\n", 1)
	if r.Err != "wc: /nofile: No such file or directory\n" {
		t.Errorf("stderr %q", r.Err)
	}
}
