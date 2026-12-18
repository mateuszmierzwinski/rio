package fields

import (
	"strings"
	"testing"
)

func TestTrTranslate(t *testing.T) {
	expect(t, run(t, "tr", "hello world\n", "a-z", "A-Z"), "HELLO WORLD\n")
	expect(t, run(t, "tr", "hello\n", "[:lower:]", "[:upper:]"), "HELLO\n")
	expect(t, run(t, "tr", "abcde\n", "abcde", "xy"), "xyyyy\n")
	expect(t, run(t, "tr", "abcde\n", "-t", "abcde", "xy"), "xycde\n")
	expect(t, run(t, "tr", "abc\n", "a-c", "[x*]"), "xxx\n")
	expect(t, run(t, "tr", "abcd\n", "a-d", "x[y*2]z"), "xyyz\n")
	expect(t, run(t, "tr", "a.b\n", ".", `\n`), "a\nb\n")
	expect(t, run(t, "tr", "a b\n", "[:space:]", `\101`), "aAbA")
	expect(t, run(t, "tr", "ab\n", "aa", "xy"), "yb\n")
	expect(t, run(t, "tr", "abc", "[=a=]", "z"), "zbc")
	expect(t, run(t, "tr", "hello\n", "-c", `a-z\n`, "X"), "hello\n")
	expect(t, run(t, "tr", "a1-b\n", "-C", `a-z\n`, "_"), "a__b\n")
}

func TestTrDeleteAndSqueeze(t *testing.T) {
	expect(t, run(t, "tr", "hello world\n", "-d", "lo"), "he wrd\n")
	expect(t, run(t, "tr", "aabbccdd\n", "-s", "a-c"), "abcdd\n")
	expect(t, run(t, "tr", "aabbcc\n", "-s", "a-c", "x"), "x\n")
	expect(t, run(t, "tr", "abc123\n", "-cd", `0-9\n`), "123\n")
	expect(t, run(t, "tr", "aaa  bbb\n", "-ds", "a", " "), " bbb\n")
}

func TestTrStreamsAcrossBlocks(t *testing.T) {
	in := strings.Repeat("a", trBlock+10) + "\n"
	expect(t, run(t, "tr", in, "-s", "a"), "a\n")
}

func TestTrErrors(t *testing.T) {
	hint := "\nTry 'tr --help' for more information.\n"
	expectFail(t, run(t, "tr", ""), 2, "tr: missing operand"+hint)
	expectFail(t, run(t, "tr", "", "a"), 2, "tr: missing operand after 'a'\nTwo strings must be given when translating."+hint)
	expectFail(t, run(t, "tr", "", "-d", "a", "b"), 2,
		"tr: extra operand 'b'\nOnly one string may be given when deleting without squeezing repeats."+hint)
	expectFail(t, run(t, "tr", "", "-ds", "a"), 2,
		"tr: missing operand after 'a'\nTwo strings must be given when both deleting and squeezing repeats."+hint)
	expectFail(t, run(t, "tr", "", "a", "b", "c"), 2, "tr: extra operand 'c'"+hint)
	expectFail(t, run(t, "tr", "", "-s", "a", "b", "c"), 2, "tr: extra operand 'c'"+hint)
	for msg, sets := range map[string][]string{
		"range-endpoints of 'z-a' are in reverse collating sequence order":                                 {"z-a", "x"},
		"invalid character class 'foo'":                                                                    {"[:foo:]", "x"},
		"the [c*] repeat construct may not appear in string1":                                              {"a[x*]", "b"},
		"when translating, the only character classes that may appear in\nstring2 are 'upper' and 'lower'": {"a", "[:digit:]"},
		"when not truncating set1, string2 must be non-empty":                                              {"a", ""},
		"only one [c*] repeat construct may appear in string2":                                             {"a", "[x*][y*]"},
		"invalid repeat count 'zz' in [c*n] construct":                                                     {"a", "[b*zz]"},
	} {
		expectFail(t, run(t, "tr", "", sets...), 1, "tr: "+msg+"\n")
	}
	if r := run(t, "tr", "", "-Q", "a", "b"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
