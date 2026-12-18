package printfmt

import "testing"

func TestFormat(t *testing.T) {
	cases := []struct {
		format string
		args   []string
		want   string
		errs   int
	}{
		{"%s-%d\n", []string{"a", "7"}, "a-7\n", 0},
		{"%s\n", []string{"x", "y"}, "x\ny\n", 0},
		{"%5.1f|%-3s|%03d", []string{"3.14159", "a", "7"}, "  3.1|a  |007", 0},
		{"%d", []string{"zz"}, "0", 1},
		{"%z", nil, "", 1},
		{"%", nil, "", 1},
		{"%ld %%", []string{"5"}, "5 %", 0},
		{"%b|%s", []string{`x\cy`, "never"}, "x", 0},
		{"%c", []string{""}, "\x00", 0},
		{"no conversions\n", []string{"ignored"}, "no conversions\n", 0},
		{"%q\n", []string{"a b"}, "'a b'\n", 0},
		{"%*d|%x|%o", []string{"4", "7", "-1", "8"}, "   7|ffffffffffffffff|10", 0},
		{"%g %e", []string{"0.5", "1"}, "0.5 1.000000e+00", 0},
	}
	for _, c := range cases {
		got, errs, _ := Format(c.format, c.args)
		if got != c.want || len(errs) != c.errs {
			t.Errorf("printf %q %q = %q %v; want %q, %d errors", c.format, c.args, got, errs, c.want, c.errs)
		}
	}
}

func TestFormatReportsABadFormat(t *testing.T) {
	if _, _, bad := Format("%y", nil); !bad {
		t.Errorf("%%y is no conversion")
	}
	if _, _, bad := Format("%s", []string{"x"}); bad {
		t.Errorf("%%s is a conversion")
	}
}

func TestFormatClampsHostileWidths(t *testing.T) {
	got, _, _ := Format("%999999999d", []string{"1"})
	if len(got) != maxPrintfWidth {
		t.Errorf("width not clamped: %d bytes", len(got))
	}
}

func BenchmarkFormat(b *testing.B) {
	for b.Loop() {
		Format("%s=%5d %x\n", []string{"port", "8131", "255"})
	}
}
