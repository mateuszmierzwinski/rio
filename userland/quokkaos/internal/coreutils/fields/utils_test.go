package fields

import (
	"math"
	"reflect"
	"testing"
)

// sampleKey is a key over field 2 to the end of field 3, for the key helpers.
var sampleKey = sortKey{startField: 2, startChar: 1, endField: 3}

func TestCharacterClasses(t *testing.T) {
	if !isBlank(' ') || !isBlank('\t') || isBlank('\n') || isBlank('a') {
		t.Error("isBlank")
	}
	if !isDigit('0') || !isDigit('9') || isDigit('a') || isDigit('/') {
		t.Error("isDigit")
	}
	if !isAlpha('a') || !isAlpha('Z') || isAlpha('1') || isAlpha('@') || isAlpha('[') {
		t.Error("isAlpha")
	}
}

func TestSkipBlanksAndRuns(t *testing.T) {
	if skipBlanks("  \tx", 0) != 3 || skipBlanks("x", 0) != 0 || skipBlanks("  ", 0) != 2 {
		t.Error("skipBlanks")
	}
	if digitRun("123ab") != 3 || digitRun("ab") != 0 || digitRun("") != 0 {
		t.Error("digitRun")
	}
	if nonDigitRun("ab12") != 2 || nonDigitRun("12") != 0 {
		t.Error("nonDigitRun")
	}
}

func TestFieldSpans(t *testing.T) {
	if got := fieldSpans(" a  bb", -1); !reflect.DeepEqual(got, []span{{0, 2}, {2, 6}}) {
		t.Errorf("blanks: %v", got)
	}
	if got := fieldSpans("a::b", ':'); !reflect.DeepEqual(got, []span{{0, 1}, {2, 2}, {3, 4}}) {
		t.Errorf("tab: %v", got)
	}
	if got := fieldSpans("", -1); len(got) != 0 {
		t.Errorf("empty: %v", got)
	}
}

func TestExtractKey(t *testing.T) {
	if got := extractKey("a b c d", sampleKey, -1); got != " b c" {
		t.Errorf("fields 2-3: %q", got)
	}
	if got := extractKey("a", sampleKey, -1); got != "" {
		t.Errorf("past the end: %q", got)
	}
	k := sortKey{startField: 1, startChar: math.MaxInt, endField: 1, endChar: math.MaxInt}
	if got := extractKey("abc def", k, -1); got != "" {
		t.Errorf("huge offsets: %q", got)
	}
}

func TestKeyStartAndEnd(t *testing.T) {
	line := "x  yz w"
	spans := fieldSpans(line, -1)
	k := sortKey{startField: 2, startChar: 2, endField: 2, endChar: 1, flags: keyFlags{blanks: true}}
	if keyStart(line, spans, k) != 4 || keyEnd(line, spans, k) != 4 {
		t.Errorf("b: %d %d", keyStart(line, spans, k), keyEnd(line, spans, k))
	}
	k = sortKey{startField: 9, startChar: 1}
	if keyStart(line, spans, k) != len(line) || keyEnd(line, spans, k) != len(line) {
		t.Error("missing field")
	}
}

func TestFlagsFromLetters(t *testing.T) {
	f, err := flagsFromLetters("nrb")
	if err != nil || f != (keyFlags{kind: 'n', reverse: true, blanks: true}) {
		t.Errorf("nrb: %+v %v", f, err)
	}
	if _, err := flagsFromLetters("gn"); err == nil || err.Error() != "options '-gn' are incompatible" {
		t.Errorf("gn: %v", err)
	}
	if _, err := flagsFromLetters("x"); err == nil {
		t.Error("unknown letter accepted")
	}
}

func TestParseKeySpec(t *testing.T) {
	k, err := parseKeySpec("2.3nr,4.5b")
	want := sortKey{startField: 2, startChar: 3, endField: 4, endChar: 5,
		flags: keyFlags{kind: 'n', reverse: true, blanks: true}}
	if err != nil || k != want {
		t.Errorf("%+v %v", k, err)
	}
	for _, bad := range []string{"0", "1.0", "x", "1x", "1.", "1,0", "1n,1g"} {
		if _, err := parseKeySpec(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestParseKeyPos(t *testing.T) {
	if f, c, o, err := parseKeyPos("3.2bn", true); err != nil || f != 3 || c != 2 || o != "bn" {
		t.Errorf("3.2bn: %d %d %q %v", f, c, o, err)
	}
	if _, c, _, err := parseKeyPos("3.0", false); err != nil || c != 0 {
		t.Error("an end may be .0")
	}
	if _, _, _, err := parseKeyPos("3.0", true); err != errKeyCharZero {
		t.Errorf("start .0: %v", err)
	}
	if _, _, _, err := parseKeyPos("", true); err != errKeyFieldStart {
		t.Errorf("empty: %v", err)
	}
}

func TestAtoiSaturating(t *testing.T) {
	if atoiSaturating("42") != 42 || atoiSaturating("99999999999999999999") != maxPos {
		t.Error("atoiSaturating")
	}
	if atoiSaturating("x") != maxPos {
		t.Error("not a number")
	}
}

func TestParseTab(t *testing.T) {
	for in, want := range map[optString]int{{}: -1, {val: ":", set: true}: ':', {val: `\0`, set: true}: 0} {
		if got, err := parseTab(in); err != nil || got != want {
			t.Errorf("%+v: %d %v", in, got, err)
		}
	}
	if _, err := parseTab(optString{set: true}); err != errEmptyTab {
		t.Errorf("empty: %v", err)
	}
	if _, err := parseTab(optString{val: "ab", set: true}); err == nil {
		t.Error("multi-character tab accepted")
	}
}

func TestSplitNumber(t *testing.T) {
	if p := splitNumber("  -007.500K"); p != (numParts{neg: true, intPart: "7", frac: "5", rest: "K"}) {
		t.Errorf("%+v", p)
	}
	if p := splitNumber("-0.0"); p.neg {
		t.Error("-0 is negative")
	}
	if p := splitNumber("abc"); p != (numParts{rest: "abc"}) {
		t.Errorf("%+v", p)
	}
}

func TestCompareHelpers(t *testing.T) {
	if compareInts(1, 2) != -1 || compareInts(2, 1) != 1 || compareInts(3, 3) != 0 {
		t.Error("compareInts")
	}
	if compareMagnitude(numParts{intPart: "10"}, numParts{intPart: "9"}) != 1 ||
		compareMagnitude(numParts{frac: "05"}, numParts{frac: "5"}) != -1 {
		t.Error("compareMagnitude")
	}
	if signOf(numParts{neg: true, intPart: "1"}) != -1 || signOf(numParts{}) != 0 || signOf(numParts{frac: "1"}) != 1 {
		t.Error("signOf")
	}
}

func TestCompareNumeric(t *testing.T) {
	if compareNumeric("10", "9") != 1 || compareNumeric("-10", "-9") != -1 || compareNumeric("1.50", "1.5") != 0 {
		t.Error("numbers")
	}
	if compareNumeric("abc", "0") != 0 || compareNumeric("-1", "x") != -1 {
		t.Error("non-numbers count as 0")
	}
}

func TestCompareHuman(t *testing.T) {
	if humanRank(splitNumber("2k")) != 1 || humanRank(splitNumber("3G")) != 3 || humanRank(splitNumber("5x")) != 0 {
		t.Error("humanRank")
	}
	if compareHuman("2K", "999") != 1 || compareHuman("1M", "2K") != 1 || compareHuman("-1M", "-2K") != -1 {
		t.Error("compareHuman")
	}
	if compareHuman("1K", "1K") != 0 || compareHuman("x", "1") != -1 {
		t.Error("compareHuman equal and non-number")
	}
}

func TestCompareGeneral(t *testing.T) {
	if v, ok := generalValue(" 1e3x"); !ok || v != 1000 {
		t.Errorf("generalValue: %v %v", v, ok)
	}
	if _, ok := generalValue("abc"); ok {
		t.Error("abc is a number")
	}
	if generalRank(0, false) != 0 || generalRank(math.NaN(), true) != 1 || generalRank(1, true) != 2 {
		t.Error("generalRank")
	}
	if compareGeneral("abc", "nan") != -1 || compareGeneral("-inf", "2") != -1 || compareGeneral("1e1", "10") != 0 {
		t.Error("compareGeneral")
	}
}

func TestMonthNumber(t *testing.T) {
	if monthNumber("  jan") != 1 || monthNumber("December") != 12 {
		t.Error("months")
	}
	if monthNumber("ja") != 0 || monthNumber("foo") != 0 {
		t.Error("non-months")
	}
}

func TestCompareVersion(t *testing.T) {
	if versionOrder("~", 0) != -1 || versionOrder("a", 0) != 'a' || versionOrder(".", 0) != '.'+256 || versionOrder("", 0) != 0 {
		t.Error("versionOrder")
	}
	if compareVersionText("a", "a.") != -1 || compareVersionText("~", "") != -1 {
		t.Error("compareVersionText")
	}
	if compareVersion("1.10", "1.9") != 1 || compareVersion("1.2~rc", "1.2") != -1 || compareVersion("a01", "a1") != 0 {
		t.Error("compareVersion")
	}
}

func TestTextKey(t *testing.T) {
	if !keepForText('a', keyFlags{dict: true}) || keepForText('!', keyFlags{dict: true}) || keepForText(1, keyFlags{nonprint: true}) {
		t.Error("keepForText")
	}
	if textKey("a-b\x01", keyFlags{fold: true, dict: true, nonprint: true}) != "AB" {
		t.Error("textKey")
	}
	if textKey("as is", keyFlags{}) != "as is" {
		t.Error("textKey without flags")
	}
}

func TestParseCutList(t *testing.T) {
	if r, err := parsePosRange("3-5", true); err != nil || r != (posRange{3, 5}) {
		t.Errorf("3-5: %v %v", r, err)
	}
	if r, err := parsePosRange("-4", false); err != nil || r != (posRange{1, 4}) {
		t.Errorf("-4: %v %v", r, err)
	}
	if _, err := parsePosRange("5-3", false); err != errDecreasingRange {
		t.Errorf("5-3: %v", err)
	}
	if n, err := parsePosition("7", true); err != nil || n != 7 {
		t.Error("parsePosition")
	}
	if _, err := parsePosition("0", true); err == nil {
		t.Error("0 accepted")
	}
	if r, err := parseList("5-,1,2 3", false); err != nil || !reflect.DeepEqual(r, []posRange{{1, 3}, {5, maxPos}}) {
		t.Errorf("parseList: %v %v", r, err)
	}
	if _, err := parseList("1,,2", false); err == nil {
		t.Error("empty item accepted")
	}
}

func TestRanges(t *testing.T) {
	if got := mergeRanges([]posRange{{5, 6}, {1, 2}, {3, 3}, {9, maxPos}, {10, 12}}); !reflect.DeepEqual(got,
		[]posRange{{1, 3}, {5, 6}, {9, maxPos}}) {
		t.Errorf("mergeRanges: %v", got)
	}
	if !rangesTouch(posRange{1, 2}, posRange{3, 4}) || rangesTouch(posRange{1, 2}, posRange{4, 5}) {
		t.Error("rangesTouch")
	}
	if got := complementRanges([]posRange{{2, 3}, {6, maxPos}}); !reflect.DeepEqual(got, []posRange{{1, 1}, {4, 5}}) {
		t.Errorf("complementRanges: %v", got)
	}
	if !inRanges([]posRange{{2, 3}}, 3) || inRanges([]posRange{{2, 3}}, 4) {
		t.Error("inRanges")
	}
}

func TestUniqKey(t *testing.T) {
	if skipFieldsAndChars(" a b c", 2, 1) != "c" || skipFieldsAndChars("ab", 0, math.MaxInt) != "" {
		t.Error("skipFieldsAndChars")
	}
	if uniqKey("x abcd", uniqOptions{skipFields: 1, skipChars: 1, width: 2}) != "ab" {
		t.Error("uniqKey")
	}
	if uniqKey("", uniqOptions{skipFields: 3, width: 2}) != "" {
		t.Error("uniqKey of an empty line")
	}
}

func TestParseDelimList(t *testing.T) {
	if got, err := parseDelimList(`a\t\0\\`); err != nil || !reflect.DeepEqual(got, []string{"a", "\t", "", "\\"}) {
		t.Errorf("%q %v", got, err)
	}
	if got, _ := parseDelimList(""); !reflect.DeepEqual(got, []string{""}) {
		t.Errorf("empty: %q", got)
	}
	if _, err := parseDelimList(`a\`); err == nil {
		t.Error("trailing backslash accepted")
	}
}

func TestParseSizeAndCount(t *testing.T) {
	for in, want := range map[string]int64{"3": 3, "2K": 2048, "1KB": 1000, "1MiB": 1 << 20, "1b": 512} {
		if got, err := parseSize(in); err != nil || got != want {
			t.Errorf("%s: %d %v", in, got, err)
		}
	}
	for _, bad := range []string{"0", "", "2x", "-1", "9E"} {
		if _, err := parseSize(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
	if n, err := parseCount("12", "x"); err != nil || n != 12 {
		t.Error("parseCount")
	}
	if _, err := parseCount("+1", "x"); err == nil {
		t.Error("+1 accepted")
	}
}

func TestParseRange(t *testing.T) {
	if r, err := parseRange("5-9"); err != nil || r != (rangeItems{5, 5}) {
		t.Errorf("%v %v", r, err)
	}
	if r, err := parseRange("3-2"); err != nil || r.n != 0 {
		t.Error("empty range")
	}
	for _, bad := range []string{"9-1", "x", "1-", "-1", "0-18446744073709551615"} {
		if _, err := parseRange(bad); err == nil {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestParseJoinFormat(t *testing.T) {
	if f, err := parseJoinField("2.3"); err != nil || f != (joinField{2, 3}) {
		t.Error("parseJoinField")
	}
	if _, err := parseJoinField("3.1"); err == nil {
		t.Error("file 3 accepted")
	}
	if got, err := parseJoinFormat("0,1.2 2.1"); err != nil || !reflect.DeepEqual(got, []joinField{{}, {1, 2}, {2, 1}}) {
		t.Errorf("%v %v", got, err)
	}
	if _, err := parseJoinFormat(","); err == nil {
		t.Error("empty format accepted")
	}
}

func TestSplitJoinFieldsAndFold(t *testing.T) {
	if got := splitJoinFields("  a \tb", ""); !reflect.DeepEqual(got, []string{"a", "b"}) {
		t.Errorf("blanks: %q", got)
	}
	if got := splitJoinFields(":a:", ":"); !reflect.DeepEqual(got, []string{"", "a", ""}) {
		t.Errorf("tab: %q", got)
	}
	if compareKeysFold("A", "a", true) != 0 || compareKeysFold("A", "a", false) != -1 {
		t.Error("compareKeysFold")
	}
}

// benchLine is a typical sort or join input line.
const benchLine = "  alpha 42 beta-1.10 2K Feb"

func BenchmarkIsBlank(b *testing.B) {
	for b.Loop() {
		isBlank('\t')
	}
}

func BenchmarkIsDigit(b *testing.B) {
	for b.Loop() {
		isDigit('7')
	}
}

func BenchmarkIsAlpha(b *testing.B) {
	for b.Loop() {
		isAlpha('q')
	}
}

func BenchmarkSkipBlanks(b *testing.B) {
	for b.Loop() {
		skipBlanks(benchLine, 0)
	}
}

func BenchmarkDigitRun(b *testing.B) {
	for b.Loop() {
		digitRun("1234567x")
	}
}

func BenchmarkNonDigitRun(b *testing.B) {
	for b.Loop() {
		nonDigitRun("beta-1.10")
	}
}

func BenchmarkFieldSpans(b *testing.B) {
	for b.Loop() {
		fieldSpans(benchLine, -1)
	}
}

func BenchmarkExtractKey(b *testing.B) {
	for b.Loop() {
		extractKey(benchLine, sampleKey, -1)
	}
}

func BenchmarkKeyStart(b *testing.B) {
	spans := fieldSpans(benchLine, -1)
	for b.Loop() {
		keyStart(benchLine, spans, sampleKey)
	}
}

func BenchmarkKeyEnd(b *testing.B) {
	spans := fieldSpans(benchLine, -1)
	for b.Loop() {
		keyEnd(benchLine, spans, sampleKey)
	}
}

func BenchmarkFlagsFromLetters(b *testing.B) {
	for b.Loop() {
		_, _ = flagsFromLetters("bnr")
	}
}

func BenchmarkParseKeySpec(b *testing.B) {
	for b.Loop() {
		_, _ = parseKeySpec("2.3nr,4.5b")
	}
}

func BenchmarkParseKeyPos(b *testing.B) {
	for b.Loop() {
		_, _, _, _ = parseKeyPos("3.2bn", true)
	}
}

func BenchmarkAtoiSaturating(b *testing.B) {
	for b.Loop() {
		atoiSaturating("123456")
	}
}

func BenchmarkParseTab(b *testing.B) {
	o := optString{val: ":", set: true}
	for b.Loop() {
		_, _ = parseTab(o)
	}
}

func BenchmarkSplitNumber(b *testing.B) {
	for b.Loop() {
		splitNumber("  -007.500K")
	}
}

func BenchmarkCompareMagnitude(b *testing.B) {
	x, y := numParts{intPart: "123", frac: "45"}, numParts{intPart: "123", frac: "5"}
	for b.Loop() {
		compareMagnitude(x, y)
	}
}

func BenchmarkCompareInts(b *testing.B) {
	for b.Loop() {
		compareInts(3, 4)
	}
}

func BenchmarkSignOf(b *testing.B) {
	p := numParts{neg: true, intPart: "1"}
	for b.Loop() {
		signOf(p)
	}
}

func BenchmarkCompareNumeric(b *testing.B) {
	for b.Loop() {
		compareNumeric("  -12.5", "-12.50")
	}
}

func BenchmarkHumanRank(b *testing.B) {
	p := splitNumber("2G")
	for b.Loop() {
		humanRank(p)
	}
}

func BenchmarkCompareHuman(b *testing.B) {
	for b.Loop() {
		compareHuman("2K", "999")
	}
}

func BenchmarkGeneralValue(b *testing.B) {
	for b.Loop() {
		_, _ = generalValue(" 1.5e3x")
	}
}

func BenchmarkGeneralRank(b *testing.B) {
	for b.Loop() {
		generalRank(1, true)
	}
}

func BenchmarkCompareGeneral(b *testing.B) {
	for b.Loop() {
		compareGeneral("1e3", "-inf")
	}
}

func BenchmarkMonthNumber(b *testing.B) {
	for b.Loop() {
		monthNumber(" Feb")
	}
}

func BenchmarkVersionOrder(b *testing.B) {
	for b.Loop() {
		versionOrder("~rc", 0)
	}
}

func BenchmarkCompareVersionText(b *testing.B) {
	for b.Loop() {
		compareVersionText("beta-", "beta.")
	}
}

func BenchmarkCompareVersion(b *testing.B) {
	for b.Loop() {
		compareVersion("1.2.10~rc1", "1.2.9")
	}
}

func BenchmarkKeepForText(b *testing.B) {
	f := keyFlags{dict: true}
	for b.Loop() {
		keepForText('!', f)
	}
}

func BenchmarkTextKey(b *testing.B) {
	f := keyFlags{fold: true, dict: true}
	for b.Loop() {
		textKey(benchLine, f)
	}
}

func BenchmarkParsePosRange(b *testing.B) {
	for b.Loop() {
		_, _ = parsePosRange("3-17", true)
	}
}

func BenchmarkParsePosition(b *testing.B) {
	for b.Loop() {
		_, _ = parsePosition("17", true)
	}
}

func BenchmarkParseList(b *testing.B) {
	for b.Loop() {
		_, _ = parseList("1,3-5,9-", false)
	}
}

func BenchmarkMergeRanges(b *testing.B) {
	rs := []posRange{{5, 6}, {1, 2}, {3, 3}, {9, maxPos}}
	for b.Loop() {
		mergeRanges(rs)
	}
}

func BenchmarkRangesTouch(b *testing.B) {
	for b.Loop() {
		rangesTouch(posRange{1, 2}, posRange{3, 4})
	}
}

func BenchmarkComplementRanges(b *testing.B) {
	rs := []posRange{{2, 3}, {6, 9}}
	for b.Loop() {
		complementRanges(rs)
	}
}

func BenchmarkInRanges(b *testing.B) {
	rs := []posRange{{2, 3}, {6, 9}}
	for b.Loop() {
		inRanges(rs, 7)
	}
}

func BenchmarkSkipFieldsAndChars(b *testing.B) {
	for b.Loop() {
		skipFieldsAndChars(benchLine, 2, 1)
	}
}

func BenchmarkUniqKey(b *testing.B) {
	o := uniqOptions{skipFields: 1, skipChars: 1, width: 4}
	for b.Loop() {
		uniqKey(benchLine, o)
	}
}

func BenchmarkParseDelimList(b *testing.B) {
	for b.Loop() {
		_, _ = parseDelimList(`,\t\n`)
	}
}

func BenchmarkParseSize(b *testing.B) {
	for b.Loop() {
		_, _ = parseSize("64KiB")
	}
}

func BenchmarkParseCount(b *testing.B) {
	for b.Loop() {
		_, _ = parseCount("1000", "number of lines")
	}
}

func BenchmarkParseRange(b *testing.B) {
	for b.Loop() {
		_, _ = parseRange("1-1000000")
	}
}

func BenchmarkParseJoinField(b *testing.B) {
	for b.Loop() {
		_, _ = parseJoinField("2.3")
	}
}

func BenchmarkParseJoinFormat(b *testing.B) {
	for b.Loop() {
		_, _ = parseJoinFormat("0,1.2,2.1")
	}
}

func BenchmarkSplitJoinFields(b *testing.B) {
	for b.Loop() {
		splitJoinFields(benchLine, "")
	}
}

func BenchmarkCompareKeysFold(b *testing.B) {
	for b.Loop() {
		compareKeysFold("Alpha", "alpha", true)
	}
}
