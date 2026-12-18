package lines

import "testing"

func TestFold(t *testing.T) {
	const in = "abcdefghij klmnop qrs\n"
	want(t, run(t, "fold", in, "-w", "8"), "abcdefgh\nij klmno\np qrs\n", 0)
	want(t, run(t, "fold", in, "-sw", "8"), "abcdefgh\nij \nklmnop \nqrs\n", 0)
	want(t, run(t, "fold", in, "-8"), "abcdefgh\nij klmno\np qrs\n", 0)
	want(t, run(t, "fold", "a\tb\tc\n", "-w", "10"), "a\tb\n\tc\n", 0)
	want(t, run(t, "fold", "a\tb\tc\n", "-b", "-w", "3"), "a\tb\n\tc\n", 0)
	want(t, run(t, "fold", "zażółć", "-w", "3"), "zaż\nółć", 0)
	want(t, run(t, "fold", "zażółć", "--bytes", "--width=3"), "za\xc5\n\xbc\xc3\xb3\n\xc5\x82\xc4\n\x87", 0)
	want(t, run(t, "fold", "short\n"), "short\n", 0)
}

func TestFoldRefusesABadWidth(t *testing.T) {
	for _, w := range []string{"0", "x"} {
		r := run(t, "fold", "", "-w", w)
		if r.Status != 1 || r.Err != "fold: invalid number of columns: '"+w+"'\n" {
			t.Errorf("%s: %+v", w, r)
		}
	}
}
