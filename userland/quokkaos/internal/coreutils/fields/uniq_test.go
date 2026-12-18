package fields

import "testing"

const uniqSample = "a\na\nb\nc\nc\nc\nd\n"

func TestUniqModes(t *testing.T) {
	expect(t, run(t, "uniq", uniqSample), "a\nb\nc\nd\n")
	expect(t, run(t, "uniq", uniqSample, "-c"), "      2 a\n      1 b\n      3 c\n      1 d\n")
	expect(t, run(t, "uniq", uniqSample, "-d"), "a\nc\n")
	expect(t, run(t, "uniq", uniqSample, "-D"), "a\na\nc\nc\nc\n")
	expect(t, run(t, "uniq", uniqSample, "-u"), "b\nd\n")
	expect(t, run(t, "uniq", uniqSample, "-du"), "")
}

func TestUniqComparedPart(t *testing.T) {
	expect(t, run(t, "uniq", "x a\ny a\nz b\n", "-f1", "-c"), "      2 x a\n      1 z b\n")
	expect(t, run(t, "uniq", "aX\nbX\n", "-s1"), "aX\n")
	expect(t, run(t, "uniq", "ab1\nab2\n", "-w2"), "ab1\n")
	expect(t, run(t, "uniq", "A\na\n", "-i"), "A\n")
	expect(t, run(t, "uniq", "a\na"), "a\n")
}

func TestUniqFilesAndOutput(t *testing.T) {
	b := newBench()
	b.FS.WriteFile("/in", "q\nq\nr\n", 0o644)
	expect(t, b.Run(Tools()["uniq"], "", "/in", "/out"), "")
	if got := b.FS.Content("/out"); got != "q\nr\n" {
		t.Errorf("OUTPUT: %q", got)
	}
	expect(t, b.Run(Tools()["uniq"], "s\ns\n", "-", "-"), "s\n")
}

func TestUniqErrors(t *testing.T) {
	expectFail(t, run(t, "uniq", "", "-cD"), 2,
		"uniq: printing all duplicated lines and repeat counts is meaningless\nTry 'uniq --help' for more information.\n")
	expectFail(t, run(t, "uniq", "", "a", "b", "c"), 2, "uniq: extra operand 'c'\nTry 'uniq --help' for more information.\n")
	expectFail(t, run(t, "uniq", "", "nofile"), 1, "uniq: nofile: No such file or directory\n")
	expectFail(t, run(t, "uniq", "", "-f", "-1"), 2,
		"uniq: invalid number of fields to skip: '-1'\nTry 'uniq --help' for more information.\n")
	if r := run(t, "uniq", "", "-Q"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
	expectFail(t, newBench().Run(Tools()["uniq"], "a\n", "-", "/no/dir/out"), 1,
		"uniq: /no/dir/out: No such file or directory\n")
}
