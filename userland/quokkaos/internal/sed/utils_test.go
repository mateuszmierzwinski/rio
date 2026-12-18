package sed

import (
	"reflect"
	"testing"
)

func TestSplitInPlace(t *testing.T) {
	cases := map[string][2][]string{
		"bare":          {{"-i", "p", "f"}, {"--in-place=", "p", "f"}},
		"suffix":        {{"-i.bak", "p"}, {"--in-place=.bak", "p"}},
		"cluster":       {{"-ni.bak", "p"}, {"-n", "--in-place=.bak", "p"}},
		"long bare":     {{"--in-place", "p"}, {"--in-place=", "p"}},
		"long suffix":   {{"--in-place=~", "p"}, {"--in-place=~", "p"}},
		"e value":       {{"-e", "-i", "f"}, {"-e", "-i", "f"}},
		"e attached":    {{"-es/i/x/", "f"}, {"-es/i/x/", "f"}},
		"ne value":      {{"-ne", "-ix", "f"}, {"-ne", "-ix", "f"}},
		"long value":    {{"--expression", "-i"}, {"--expression", "-i"}},
		"after --":      {{"--", "-i"}, {"--", "-i"}},
		"operand":       {{"p", "-"}, {"p", "-"}},
		"no i":          {{"-nE", "p"}, {"-nE", "p"}},
		"e last no arg": {{"-e"}, {"-e"}},
	}
	for name, c := range cases {
		if got := splitInPlace(c[0]); !reflect.DeepEqual(got, c[1]) {
			t.Errorf("%s: %q, want %q", name, got, c[1])
		}
	}
}

func TestAppendCluster(t *testing.T) {
	if out, skip := appendCluster(nil, "-si", nil); !reflect.DeepEqual(out, []string{"-s", "--in-place="}) || skip {
		t.Errorf("%q %v", out, skip)
	}
	if out, skip := appendCluster(nil, "-f", []string{"x"}); !reflect.DeepEqual(out, []string{"-f", "x"}) || !skip {
		t.Errorf("%q %v", out, skip)
	}
}

func TestConvertSedEscapes(t *testing.T) {
	for in, want := range map[string]string{`a\nb`: "a\nb", `\t`: "\t", `\\n`: `\\n`, `\.`: `\.`, `x\`: `x\`, "plain": "plain"} {
		if got := convertSedEscapes(in); got != want {
			t.Errorf("%q: %q, want %q", in, got, want)
		}
	}
}

func TestCompileRegex(t *testing.T) {
	re, err := compileRegex(`a\+b`, false, true, false)
	if err != nil || !re.MatchString("xAAB") {
		t.Errorf("BRE icase: %v", err)
	}
	if re, _ := compileRegex(`^b$`, true, false, true); !re.MatchString("a\nb") {
		t.Error("multiline")
	}
	if re, _ := compileRegex(`a.b`, false, false, false); !re.MatchString("a\nb") {
		t.Error("dot and newline")
	}
	if _, err := compileRegex(`\(a\)\1`, false, false, false); err == nil {
		t.Error("back-reference accepted")
	}
	if _, err := compileRegex(`[a`, false, false, false); err == nil {
		t.Error("unterminated bracket accepted")
	}
}

func TestParseReplacement(t *testing.T) {
	parts, maxRef := parseReplacement(`x&\2\U\n\&\q`)
	want := []replPart{{kind: replLiteral, text: "x"}, {kind: replGroup}, {kind: replGroup, group: 2},
		{kind: replCase, op: 'U'}, {kind: replLiteral, text: "\n&q"}}
	if !reflect.DeepEqual(parts, want) || maxRef != 2 {
		t.Errorf("%+v %d", parts, maxRef)
	}
	if parts, maxRef := parseReplacement(`\`); len(parts) != 1 || parts[0].text != `\` || maxRef != 0 {
		t.Errorf("trailing backslash: %+v", parts)
	}
}

func TestEscapedReplPart(t *testing.T) {
	if p := escapedReplPart('7'); p.kind != replGroup || p.group != 7 {
		t.Error("group")
	}
	if p := escapedReplPart('t'); p.text != "\t" {
		t.Error("tab")
	}
	if p := escapedReplPart('/'); p.kind != replLiteral || p.text != "/" {
		t.Error("other")
	}
}

func TestAppendReplPart(t *testing.T) {
	parts := appendReplPart([]replPart{{kind: replLiteral, text: "a"}}, replPart{kind: replLiteral, text: "b"})
	if len(parts) != 1 || parts[0].text != "ab" {
		t.Error("merge")
	}
	if parts = appendReplPart(parts, replPart{kind: replGroup}); len(parts) != 2 {
		t.Error("group merged")
	}
}

func TestExpandReplacement(t *testing.T) {
	parts, _ := parseReplacement(`\u\1-\L\2\E!\3`)
	loc := []int{0, 7, 0, 3, 4, 7, -1, -1}
	if got := expandReplacement(parts, "abc DEF", loc); got != "Abc-def!" {
		t.Errorf("%q", got)
	}
	if got := expandReplacement(nil, "x", []int{0, 1}); got != "" {
		t.Errorf("empty: %q", got)
	}
}

func TestGroupText(t *testing.T) {
	if groupText("abc", []int{0, 3, 1, 2}, 1) != "b" {
		t.Error("group 1")
	}
	if groupText("abc", []int{0, 3, -1, -1}, 1) != "" || groupText("abc", []int{0, 3}, 5) != "" {
		t.Error("missing group")
	}
}

func TestCaseBuilder(t *testing.T) {
	var cb caseBuilder
	cb.setCase('U')
	cb.add("ab")
	cb.setCase('l')
	cb.add("")
	cb.add("CD")
	cb.setCase('E')
	cb.add("éF")
	if string(cb.out) != "ABcDéF" {
		t.Errorf("%q", cb.out)
	}
}

func TestConvertRune(t *testing.T) {
	if convertRune('é', 'U') != 'É' || convertRune('A', 'l') != 'a' {
		t.Error("convert")
	}
	if convertRune('1', 'u') != '1' {
		t.Error("digit changed")
	}
}

func TestDecodeYString(t *testing.T) {
	if got := string(decodeYString(`a\nb\\c\tż`)); got != "a\nb\\c\tż" {
		t.Errorf("%q", got)
	}
	if got := string(decodeYString(`\q\`)); got != `\q\` {
		t.Errorf("unknown escape: %q", got)
	}
}

func TestBuildTranslitAndTranslit(t *testing.T) {
	tab, ok := buildTranslit("abc", "xyz")
	if !ok || translit("aabbcd", tab) != "xxyyzd" {
		t.Error("translit")
	}
	if _, ok := buildTranslit("ab", "x"); ok {
		t.Error("different lengths accepted")
	}
	if translit("", tab) != "" {
		t.Error("empty")
	}
}

func TestStepMatches(t *testing.T) {
	if !stepMatches(5, 1, 2) || !stepMatches(4, 0, 4) || !stepMatches(3, 3, 0) {
		t.Error("should match")
	}
	if stepMatches(4, 1, 2) || stepMatches(1, 3, 2) || stepMatches(4, 3, 0) {
		t.Error("should not match")
	}
}

func TestBackupName(t *testing.T) {
	for in, want := range map[[2]string]string{
		{"/w/a", ".bak"}: "/w/a.bak", {"/w/a", "old_*"}: "/w/old_a", {"/w/a", "/b/*.x"}: "/b/a.x", {"a", "*~"}: "a~",
	} {
		if got := backupName(in[0], in[1]); got != want {
			t.Errorf("%q: %q, want %q", in, got, want)
		}
	}
}

func TestCharClasses(t *testing.T) {
	if !isBlank(' ') || !isBlank('\t') || isBlank('\n') {
		t.Error("isBlank")
	}
	if !isSpace('\n') || !isSpace('\v') || isSpace('x') {
		t.Error("isSpace")
	}
	if !isDigit('0') || !isDigit('9') || isDigit('a') {
		t.Error("isDigit")
	}
}

func TestFormatList(t *testing.T) {
	if got := formatList("a\x7f\\", 0); got != `a\177\\$`+"\n" {
		t.Errorf("%q", got)
	}
	if got := formatList("abcd", 3); got != "ab\\\ncd$\n" {
		t.Errorf("wrap: %q", got)
	}
	if got := formatList("", 70); got != "$\n" {
		t.Errorf("empty: %q", got)
	}
}

func BenchmarkSplitInPlace(b *testing.B) {
	args := []string{"-ni.bak", "-e", "s/a/b/", "--in-place", "f"}
	for b.Loop() {
		splitInPlace(args)
	}
}

func BenchmarkAppendCluster(b *testing.B) {
	for b.Loop() {
		appendCluster(nil, "-nsi.bak", nil)
	}
}

func BenchmarkConvertSedEscapes(b *testing.B) {
	for b.Loop() {
		convertSedEscapes(`[^\n]*\t\.x\n`)
	}
}

func BenchmarkCompileRegex(b *testing.B) {
	for b.Loop() {
		_, _ = compileRegex(`^\(a\|b\)\+[[:digit:]]*$`, false, true, false)
	}
}

func BenchmarkParseReplacement(b *testing.B) {
	for b.Loop() {
		parseReplacement(`<\1>\U&\E-\n`)
	}
}

func BenchmarkEscapedReplPart(b *testing.B) {
	for b.Loop() {
		escapedReplPart('n')
	}
}

func BenchmarkAppendReplPart(b *testing.B) {
	for b.Loop() {
		appendReplPart([]replPart{{kind: replLiteral, text: "a"}}, replPart{kind: replLiteral, text: "b"})
	}
}

func BenchmarkExpandReplacement(b *testing.B) {
	parts, _ := parseReplacement(`\u\1-\L\2`)
	loc := []int{0, 7, 0, 3, 4, 7}
	for b.Loop() {
		expandReplacement(parts, "abc DEF", loc)
	}
}

func BenchmarkGroupText(b *testing.B) {
	for b.Loop() {
		groupText("abc", []int{0, 3, 1, 2}, 1)
	}
}

func BenchmarkCaseBuilder(b *testing.B) {
	for b.Loop() {
		var cb caseBuilder
		cb.setCase('U')
		cb.add("hello world")
	}
}

func BenchmarkConvertRune(b *testing.B) {
	for b.Loop() {
		convertRune('é', 'U')
	}
}

func BenchmarkDecodeYString(b *testing.B) {
	for b.Loop() {
		decodeYString(`abc\n\\def`)
	}
}

func BenchmarkBuildTranslit(b *testing.B) {
	for b.Loop() {
		buildTranslit("abcdefghij", "ABCDEFGHIJ")
	}
}

func BenchmarkTranslit(b *testing.B) {
	tab, _ := buildTranslit("abc", "xyz")
	for b.Loop() {
		translit("the quick brown fox", tab)
	}
}

func BenchmarkStepMatches(b *testing.B) {
	for b.Loop() {
		stepMatches(1001, 1, 10)
	}
}

func BenchmarkBackupName(b *testing.B) {
	for b.Loop() {
		backupName("/w/a", "old_*")
	}
}

func BenchmarkCharClasses(b *testing.B) {
	for b.Loop() {
		_ = isBlank(' ') && isSpace('\n') && isDigit('5')
	}
}

func BenchmarkFormatList(b *testing.B) {
	for b.Loop() {
		formatList("a\tb\\c\x01 some longer text here", 10)
	}
}
