package printfmt

import "testing"

func TestEscapes(t *testing.T) {
	cases := []struct {
		in    string
		bMode bool
		want  string
		stop  bool
	}{
		{`a\tb\n`, true, "a\tb\n", false}, {`\0101\x42`, true, "AB", false}, {`\0`, true, "\x00", false},
		{`x\cy`, true, "x", true}, {`\101`, false, "A", false}, {`\"\'`, false, `"'`, false},
		{`\q\`, false, `\q\`, false}, {`\x`, true, `\x`, false}, {`\c`, false, `\c`, false},
	}
	for _, c := range cases {
		got, stop := expandEscapes(c.in, c.bMode)
		if got != c.want || stop != c.stop {
			t.Errorf("expandEscapes(%q, %v) = %q %v; want %q %v", c.in, c.bMode, got, stop, c.want, c.stop)
		}
	}
}

func TestExpandEscapesIsEchoMode(t *testing.T) {
	if got, stop := ExpandEscapes(`a\0101\cb`); got != "aA" || !stop {
		t.Errorf("ExpandEscapes = %q %v", got, stop)
	}
	if got, stop := ExpandEscapes(`\101`); got != `\101` || stop {
		t.Errorf("\\101 is not an escape in echo mode: %q %v", got, stop)
	}
}

func BenchmarkExpandEscapes(b *testing.B) {
	for b.Loop() {
		expandEscapes(`a\tb\0101\x41\n`, true)
	}
}

func BenchmarkEscapeAt(b *testing.B) {
	for b.Loop() {
		escapeAt(`\x41`, false)
	}
}

func BenchmarkNumericEscape(b *testing.B) {
	for b.Loop() {
		numericEscape(`\101`, 1, 8, 3)
	}
}

func BenchmarkOctalZeroEscape(b *testing.B) {
	for b.Loop() {
		octalZeroEscape(`\0101`)
	}
}
