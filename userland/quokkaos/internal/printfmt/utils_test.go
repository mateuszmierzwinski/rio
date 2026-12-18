package printfmt

import "testing"

func TestParseCInt(t *testing.T) {
	good := map[string]int64{"": 0, "42": 42, "-5": -5, "+7": 7, " 9": 9, "0x1f": 31, "010": 8, "'A": 65, `"a`: 97, "'": 0, "0": 0}
	for in, want := range good {
		if v, ok := parseCInt(in); !ok || v != want {
			t.Errorf("parseCInt(%q) = %d %v, want %d", in, v, ok, want)
		}
	}
	for in, prefix := range map[string]int64{"12x": 12, "abc": 0, "08": 0, "0x": 0, "1 ": 1} {
		if v, ok := parseCInt(in); ok || v != prefix {
			t.Errorf("parseCInt(%q) = %d %v, want invalid with %d", in, v, ok, prefix)
		}
	}
}

func BenchmarkParseCInt(b *testing.B) {
	for b.Loop() {
		parseCInt("0x7fff")
	}
}

func BenchmarkParseCDigits(b *testing.B) {
	for b.Loop() {
		parseCDigits("123456")
	}
}

func TestDigitHelpers(t *testing.T) {
	if !digitIn('7', 8) || digitIn('8', 8) || !digitIn('f', 16) || digitIn('g', 16) {
		t.Error("digitIn")
	}
	if digitValue('a') != 10 || digitValue('F') != 15 || digitValue('z') != 99 {
		t.Error("digitValue")
	}
	if spanOf("--x", "-") != "--" || spanOf("x", "-") != "" {
		t.Error("spanOf")
	}
	if clampWidth(1<<40) != maxPrintfWidth || clampWidth(-1<<40) != -maxPrintfWidth || clampWidth(5) != 5 {
		t.Error("clampWidth")
	}
}

func BenchmarkDigitIn(b *testing.B) {
	for b.Loop() {
		digitIn('e', 16)
	}
}

func BenchmarkDigitValue(b *testing.B) {
	for b.Loop() {
		digitValue('E')
	}
}

func BenchmarkSpanOf(b *testing.B) {
	for b.Loop() {
		spanOf("-+ #0%d", "-+ #0")
	}
}

func BenchmarkClampWidth(b *testing.B) {
	for b.Loop() {
		clampWidth(999999)
	}
}

func TestShellQuote(t *testing.T) {
	cases := map[string]string{
		"": "''", "plain/path-1.txt": "plain/path-1.txt", "a b": "'a b'", "it's": `'it'\''s'`,
		"a\nb": `$'a\nb'`, "\x01'\\": `$'\x01\'\\'`,
	}
	for in, want := range cases {
		if got := shellQuote(in); got != want {
			t.Errorf("shellQuote(%q) = %q, want %q", in, got, want)
		}
	}
}

func TestHasControlAndAnsiCEscape(t *testing.T) {
	if !hasControl("a\x7f") || hasControl("plain") {
		t.Error("hasControl")
	}
	if got := ansiCEscape("\t\x02"); got != `\t\x02` {
		t.Errorf("ansiCEscape = %q", got)
	}
	if got := ansiCEscape("plain"); got != "plain" {
		t.Errorf("ansiCEscape changed plain text: %q", got)
	}
}

func BenchmarkShellQuote(b *testing.B) {
	for b.Loop() {
		shellQuote("it's a\tword")
	}
}

func BenchmarkHasControl(b *testing.B) {
	for b.Loop() {
		hasControl("no control characters here")
	}
}

func BenchmarkAnsiCEscape(b *testing.B) {
	for b.Loop() {
		ansiCEscape("a\tb\x01'")
	}
}

func TestIsEchoOption(t *testing.T) {
	for _, w := range []string{"-n", "-e", "-E", "-neE"} {
		if !isEchoOption(w) {
			t.Errorf("%q is an option", w)
		}
	}
	for _, w := range []string{"-", "--", "-x", "-nx", "n", ""} {
		if isEchoOption(w) {
			t.Errorf("%q is no option", w)
		}
	}
}

func BenchmarkIsEchoOption(b *testing.B) {
	for b.Loop() {
		isEchoOption("-neE")
	}
}
