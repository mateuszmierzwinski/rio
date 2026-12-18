package fields

import "testing"

func TestCutBytes(t *testing.T) {
	expect(t, run(t, "cut", "abcdef\n", "-b2-3,5"), "bce\n")
	expect(t, run(t, "cut", "abcdef\n", "-c-2,5-", "--output-delimiter=:"), "ab:ef\n")
	expect(t, run(t, "cut", "abcdef\n", "-b2-", "--complement"), "a\n")
	expect(t, run(t, "cut", "abc\n", "-b", "1 3"), "ac\n")
	expect(t, run(t, "cut", "abc", "-b", "9"), "\n")
}

func TestCutFields(t *testing.T) {
	expect(t, run(t, "cut", "a:b:c\nnodelim\n", "-d:", "-f2"), "b\nnodelim\n")
	expect(t, run(t, "cut", "a:b:c\nnodelim\n", "-d:", "-f1,3", "-s", "--output-delimiter= "), "a c\n")
	expect(t, run(t, "cut", "a\tb\tc", "-f2-"), "b\tc\n")
	expect(t, run(t, "cut", "a:b:c\n", "-d:", "-f2", "--complement"), "a:c\n")
}

func TestCutFiles(t *testing.T) {
	b := newBench()
	b.FS.WriteFile("/f", "1,2\n", 0o644)
	r := b.Run(Tools()["cut"], "x,y\n", "-d,", "-f2", "/f", "-", "/missing")
	expectFail(t, r, 1, "cut: /missing: No such file or directory\n")
	if r.Out != "2\ny\n" {
		t.Errorf("out %q", r.Out)
	}
}

func TestCutErrors(t *testing.T) {
	hint := "\nTry 'cut --help' for more information.\n"
	for msg, args := range map[string][]string{
		"fields are numbered from 1":                                                   {"-f", "0"},
		"byte/character positions are numbered from 1":                                 {"-b", "1,,2"},
		"you must specify a list of bytes, characters, or fields":                      {},
		"only one type of list may be specified":                                       {"-b1", "-f1"},
		"the delimiter must be a single character":                                     {"-d", "ab", "-f1"},
		"invalid decreasing range":                                                     {"-b", "3-1"},
		"invalid range with no endpoint: -":                                            {"-b", "-"},
		"an input delimiter may be specified only when operating on fields":            {"-d:", "-b1"},
		"suppressing non-delimited lines makes sense\n\tonly when operating on fields": {"-s", "-b1"},
		"invalid field value 'x'":                                                      {"-f", "x"},
		"invalid byte/character position 'x'":                                          {"-b", "x"},
	} {
		expectFail(t, run(t, "cut", "", args...), 2, "cut: "+msg+hint)
	}
	if r := run(t, "cut", "", "-Q"); r.Status != 2 {
		t.Errorf("bad option: status %d", r.Status)
	}
}
