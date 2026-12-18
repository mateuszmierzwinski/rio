package lines

import "testing"

func TestExpand(t *testing.T) {
	want(t, run(t, "expand", "a\tbc\n", "-t", "4"), "a   bc\n", 0)
	want(t, run(t, "expand", "\ta\tb\n", "-i", "-t4"), "    a\tb\n", 0)
	want(t, run(t, "expand", "a\tb\tc\n", "-t", "2,5"), "a b  c\n", 0)
	want(t, run(t, "expand", "a\tb\tc\td\n", "-t", "2 5"), "a b  c d\n", 0)
	want(t, run(t, "expand", "\tx\n"), "        x\n", 0)
	want(t, run(t, "expand", "\tx\n", "-2"), "  x\n", 0)
	want(t, run(t, "expand", "ab\b\tx\n", "--tabs=4"), "ab\b   x\n", 0)
}

func TestExpandRefusesBadStops(t *testing.T) {
	for _, s := range []string{"0", "4,2", "x", ","} {
		r := run(t, "expand", "", "-t", s)
		if r.Status != 1 || r.Err != "expand: invalid tab size: '"+s+"'\n" {
			t.Errorf("%s: %+v", s, r)
		}
	}
}

func TestUnexpand(t *testing.T) {
	const in = "                a       b\n"
	want(t, run(t, "unexpand", in), "\t\ta       b\n", 0)
	want(t, run(t, "unexpand", in, "-a"), "\t\ta\tb\n", 0)
	want(t, run(t, "unexpand", "abcdefg h\n", "-a"), "abcdefg h\n", 0)
	want(t, run(t, "unexpand", "abcdefg   x\n", "-a"), "abcdefg\t  x\n", 0)
	want(t, run(t, "unexpand", "  a\n", "-t", "2"), "\ta\n", 0)
	want(t, run(t, "unexpand", " \ta\n"), "\ta\n", 0)
	want(t, run(t, "unexpand", "    a\n", "-t", "2", "--first-only"), "\t\ta\n", 0)
	want(t, run(t, "unexpand", "    a  b\n", "-t", "2"), "\t\ta\t b\n", 0)
	want(t, run(t, "unexpand", "    a  b\n", "-t", "2", "--first-only"), "\t\ta  b\n", 0)
	want(t, run(t, "unexpand", "          x\n", "-t", "2,4"), "\t\t      x\n", 0)
	want(t, run(t, "unexpand", "   ", "-t", "2"), "\t ", 0)
}
