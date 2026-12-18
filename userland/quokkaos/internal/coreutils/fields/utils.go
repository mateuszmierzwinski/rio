package fields

import (
	"math"
	"regexp"
	"slices"
	"strconv"
	"strings"
)

// maxPos stands for "to the end" in an open cut range.
const maxPos = math.MaxInt

// sortOrderLetters are sort's ordering options, which a -k may carry too.
const sortOrderLetters = "bdfghiMnrV"

// letterFlags is what each ordering letter sets in a key's flags.
var letterFlags = map[byte]keyFlags{
	'b': {blanks: true}, 'd': {dict: true}, 'f': {fold: true}, 'i': {nonprint: true}, 'r': {reverse: true},
	'g': {kind: 'g'}, 'h': {kind: 'h'}, 'M': {kind: 'M'}, 'n': {kind: 'n'}, 'V': {kind: 'V'},
}

// months is -M's order: an unknown name sorts before JAN.
var months = map[string]int{"JAN": 1, "FEB": 2, "MAR": 3, "APR": 4, "MAY": 5, "JUN": 6,
	"JUL": 7, "AUG": 8, "SEP": 9, "OCT": 10, "NOV": 11, "DEC": 12}

// humanSuffixes are -h's magnitudes, in order.
const humanSuffixes = "KMGTPEZYRQ"

// generalNumber is the number -g reads at the start of a key, as strtod
// would: decimal, hexadecimal, infinity or NaN.
var generalNumber = regexp.MustCompile(`^[ \t]*[-+]?(?i:inf(inity)?|nan|0x[0-9a-f]*\.?[0-9a-f]*(p[-+]?[0-9]+)?|[0-9]*\.?[0-9]*(e[-+]?[0-9]+)?)`)

// sizeSuffixes are split -b's multipliers.
var sizeSuffixes = map[string]int64{"": 1, "b": 512,
	"K": 1 << 10, "k": 1 << 10, "KiB": 1 << 10, "KB": 1e3,
	"M": 1 << 20, "m": 1 << 20, "MiB": 1 << 20, "MB": 1e6,
	"G": 1 << 30, "GiB": 1 << 30, "GB": 1e9,
	"T": 1 << 40, "TiB": 1 << 40, "TB": 1e12,
	"P": 1 << 50, "PiB": 1 << 50, "PB": 1e15,
	"E": 1 << 60, "EiB": 1 << 60, "EB": 1e18,
}

// delimEscapes are paste -d's backslash escapes; \0 is no delimiter at all.
var delimEscapes = map[byte]string{'0': "", 't': "\t", 'n': "\n", '\\': "\\", 'b': "\b", 'f': "\f", 'r': "\r", 'v': "\v"}

// isBlank is whether c is a blank: a space or a tab.
func isBlank(c byte) bool { return c == ' ' || c == '\t' }

// isDigit is whether c is an ASCII digit.
func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// isAlpha is whether c is an ASCII letter.
func isAlpha(c byte) bool { return (c|0x20) >= 'a' && (c|0x20) <= 'z' }

// skipBlanks is the index of the first non-blank of s at or after i.
func skipBlanks(s string, i int) int {
	for i < len(s) && isBlank(s[i]) {
		i++
	}
	return i
}

// digitRun is how many digits s starts with.
func digitRun(s string) int {
	n := 0
	for n < len(s) && isDigit(s[n]) {
		n++
	}
	return n
}

// fieldSpans is where each field of line lies: split at every tab byte
// when tab >= 0, else (GNU sort's default) each field is a run of blanks
// followed by the non-blanks up to the next blank.
func fieldSpans(line string, tab int) []span {
	var spans []span
	if tab >= 0 {
		start := 0
		for i := 0; i < len(line); i++ {
			if line[i] == byte(tab) { // #nosec G115 -- parseTab yields a single byte (0..255) when tab >= 0
				spans = append(spans, span{start, i})
				start = i + 1
			}
		}
		return append(spans, span{start, len(line)})
	}
	for i := 0; i < len(line); {
		start := i
		i = skipBlanks(line, i)
		for i < len(line) && !isBlank(line[i]) {
			i++
		}
		spans = append(spans, span{start, i})
	}
	return spans
}

// extractKey is the part of line sort key k covers, as GNU's begfield and
// limfield find it; "" when the key lies past the line's end.
func extractKey(line string, k sortKey, tab int) string {
	spans := fieldSpans(line, tab)
	start, end := keyStart(line, spans, k), keyEnd(line, spans, k)
	if end <= start {
		return ""
	}
	return line[start:end]
}

// keyStart is the index at which key k begins in line.
func keyStart(line string, spans []span, k sortKey) int {
	if k.startField > len(spans) {
		return len(line)
	}
	p := spans[k.startField-1].start
	if k.flags.blanks {
		p = skipBlanks(line, p)
	}
	return p + min(k.startChar-1, len(line)-p)
}

// keyEnd is the index at which key k ends in line.
func keyEnd(line string, spans []span, k sortKey) int {
	if k.endField == 0 || k.endField > len(spans) {
		return len(line)
	}
	sp := spans[k.endField-1]
	if k.endChar == 0 {
		return sp.end
	}
	p := sp.start
	if k.flags.blanks {
		p = skipBlanks(line, p)
	}
	return p + min(k.endChar, len(line)-p)
}

// flagsFromLetters is the key flags ordering letters such as "nr" ask
// for; two kinds at once (-n with -g) are refused.
func flagsFromLetters(letters string) (keyFlags, error) {
	var f keyFlags
	kinds := ""
	for i := 0; i < len(letters); i++ {
		add, ok := letterFlags[letters[i]]
		if !ok {
			return keyFlags{}, invalidValueError{"ordering option", letters[i : i+1]}
		}
		if add.kind != 0 && !strings.ContainsRune(kinds, rune(add.kind)) {
			kinds += string(add.kind)
			f.kind = add.kind
		}
		f = keyFlags{kind: f.kind, reverse: f.reverse || add.reverse, fold: f.fold || add.fold,
			blanks: f.blanks || add.blanks, dict: f.dict || add.dict, nonprint: f.nonprint || add.nonprint}
	}
	if len(kinds) > 1 {
		return keyFlags{}, incompatibleError(kinds)
	}
	return f, nil
}

// parseKeySpec reads a -k KEYDEF: F[.C][OPTS][,F[.C][OPTS]].
func parseKeySpec(spec string) (sortKey, error) {
	pos1, pos2, has2 := strings.Cut(spec, ",")
	field, char, opts, err := parseKeyPos(pos1, true)
	if err != nil {
		return sortKey{}, keySpecError{err, spec}
	}
	k := sortKey{startField: field, startChar: char}
	if has2 {
		var opts2 string
		if k.endField, k.endChar, opts2, err = parseKeyPos(pos2, false); err != nil {
			return sortKey{}, keySpecError{err, spec}
		}
		opts += opts2
	}
	if strings.Trim(opts, sortOrderLetters) != "" {
		return sortKey{}, keySpecError{errStrayKeyChar, spec}
	}
	if k.flags, err = flagsFromLetters(opts); err != nil {
		return sortKey{}, err
	}
	return k, nil
}

// parseKeyPos reads one F[.C][OPTS]. A start's character counts from 1; an
// end's may be 0, meaning the end of the field. A number too large for an
// int is as good as the end.
func parseKeyPos(pos string, start bool) (field, char int, opts string, err error) {
	n := digitRun(pos)
	if n == 0 {
		return 0, 0, "", errKeyFieldStart
	}
	if field = atoiSaturating(pos[:n]); field == 0 {
		return 0, 0, "", errKeyFieldZero
	}
	rest := pos[n:]
	if start {
		char = 1
	}
	if strings.HasPrefix(rest, ".") {
		m := digitRun(rest[1:])
		if m == 0 {
			return 0, 0, "", errKeyCharStart
		}
		if char = atoiSaturating(rest[1 : 1+m]); start && char == 0 {
			return 0, 0, "", errKeyCharZero
		}
		rest = rest[1+m:]
	}
	return field, char, rest, nil
}

// atoiSaturating is the value of a run of digits, maxPos when it overflows.
func atoiSaturating(digits string) int {
	n, err := strconv.Atoi(digits)
	if err != nil {
		return maxPos
	}
	return n
}

// parseTab is sort's -t byte, -1 when none was given; "\0" is NUL.
func parseTab(o optString) (int, error) {
	switch {
	case !o.set:
		return -1, nil
	case o.val == "":
		return 0, errEmptyTab
	case o.val == `\0`:
		return 0, nil
	case len(o.val) > 1:
		return 0, multiTabError(o.val)
	}
	return int(o.val[0]), nil
}

// splitNumber reads the number -n and -h see at the start of s: leading
// blanks, an optional minus, digits, an optional fraction.
func splitNumber(s string) numParts {
	s = s[skipBlanks(s, 0):]
	var p numParts
	if strings.HasPrefix(s, "-") {
		p.neg, s = true, s[1:]
	}
	n := digitRun(s)
	p.intPart, s = strings.TrimLeft(s[:n], "0"), s[n:]
	if strings.HasPrefix(s, ".") {
		m := digitRun(s[1:])
		p.frac, s = strings.TrimRight(s[1:1+m], "0"), s[1+m:]
	}
	p.rest = s
	if p.intPart == "" && p.frac == "" {
		p.neg = false
	}
	return p
}

// compareMagnitude orders two unsigned numbers given as their parts, at
// any length.
func compareMagnitude(a, b numParts) int {
	if len(a.intPart) != len(b.intPart) {
		return compareInts(len(a.intPart), len(b.intPart))
	}
	if d := strings.Compare(a.intPart, b.intPart); d != 0 {
		return d
	}
	return strings.Compare(a.frac, b.frac)
}

// compareInts is -1, 0 or 1 as a is below, equal to or above b.
func compareInts(a, b int) int {
	switch {
	case a < b:
		return -1
	case a > b:
		return 1
	}
	return 0
}

// signOf is -1, 0 or 1 for a negative, zero or positive number.
func signOf(p numParts) int {
	switch {
	case p.neg:
		return -1
	case p.intPart == "" && p.frac == "":
		return 0
	}
	return 1
}

// compareNumeric is sort -n: by numeric value, a non-number counting as 0.
func compareNumeric(a, b string) int {
	pa, pb := splitNumber(a), splitNumber(b)
	if sa, sb := signOf(pa), signOf(pb); sa != sb {
		return compareInts(sa, sb)
	}
	d := compareMagnitude(pa, pb)
	if pa.neg {
		return -d
	}
	return d
}

// humanRank is the magnitude of the -h suffix right after a number (K is
// 1, M 2 …), 0 for none.
func humanRank(p numParts) int {
	if p.rest == "" {
		return 0
	}
	c := p.rest[0]
	if c == 'k' {
		c = 'K'
	}
	return strings.IndexByte(humanSuffixes, c) + 1
}

// compareHuman is sort -h: by sign, then by suffix (2K above 999), then
// by number.
func compareHuman(a, b string) int {
	pa, pb := splitNumber(a), splitNumber(b)
	if sa, sb := signOf(pa), signOf(pb); sa != sb {
		return compareInts(sa, sb)
	}
	d := compareInts(humanRank(pa), humanRank(pb))
	if d == 0 {
		d = compareMagnitude(pa, pb)
	}
	if pa.neg {
		return -d
	}
	return d
}

// generalValue is the floating-point number s starts with; ok is false
// when it starts with none.
func generalValue(s string) (float64, bool) {
	m := strings.TrimLeft(generalNumber.FindString(s), " \t")
	f, err := strconv.ParseFloat(m, 64)
	if err != nil {
		f, err = strconv.ParseFloat(strings.TrimRight(m, "eEpP+-"), 64)
	}
	return f, err == nil
}

// generalRank is where a -g key sorts among the kinds of value: no number
// first, then NaN, then numbers.
func generalRank(f float64, ok bool) int {
	switch {
	case !ok:
		return 0
	case math.IsNaN(f):
		return 1
	}
	return 2
}

// compareGeneral is sort -g: by floating-point value.
func compareGeneral(a, b string) int {
	fa, oka := generalValue(a)
	fb, okb := generalValue(b)
	ra, rb := generalRank(fa, oka), generalRank(fb, okb)
	if ra != rb || ra < 2 {
		return compareInts(ra, rb)
	}
	switch {
	case fa < fb:
		return -1
	case fa > fb:
		return 1
	}
	return 0
}

// monthNumber is -M's value of s: 1 for JAN to 12 for DEC, 0 otherwise.
func monthNumber(s string) int {
	s = s[skipBlanks(s, 0):]
	if len(s) < 3 {
		return 0
	}
	return months[strings.ToUpper(s[:3])]
}

// versionOrder is a character's weight in Debian's version order: the
// end of the string 0, '~' below it, letters, then everything else.
func versionOrder(s string, i int) int {
	switch {
	case i >= len(s) || isDigit(s[i]):
		return 0
	case s[i] == '~':
		return -1
	case isAlpha(s[i]):
		return int(s[i])
	}
	return int(s[i]) + 256
}

// compareVersionText orders the non-digit parts of two versions.
func compareVersionText(a, b string) int {
	for i := 0; i < len(a) || i < len(b); i++ {
		if d := versionOrder(a, i) - versionOrder(b, i); d != 0 {
			return compareInts(d, 0)
		}
	}
	return 0
}

// nonDigitRun is how many non-digits s starts with.
func nonDigitRun(s string) int {
	return len(s) - len(strings.TrimLeftFunc(s, func(r rune) bool { return r < '0' || r > '9' }))
}

// compareVersion is sort -V: alternating non-digit and digit parts, the
// digit parts by value, as GNU's filevercmp (Debian's verrevcmp) orders.
func compareVersion(a, b string) int {
	for a != "" || b != "" {
		na, nb := nonDigitRun(a), nonDigitRun(b)
		if d := compareVersionText(a[:na], b[:nb]); d != 0 {
			return d
		}
		a, b = a[na:], b[nb:]
		da, db := digitRun(a), digitRun(b)
		pa, pb := numParts{intPart: strings.TrimLeft(a[:da], "0")}, numParts{intPart: strings.TrimLeft(b[:db], "0")}
		if d := compareMagnitude(pa, pb); d != 0 {
			return d
		}
		a, b = a[da:], b[db:]
	}
	return 0
}

// keepForText is whether -d and -i keep byte c in a text key.
func keepForText(c byte, f keyFlags) bool {
	if f.dict && !isBlank(c) && !isDigit(c) && !isAlpha(c) {
		return false
	}
	return !f.nonprint || (c >= ' ' && c < 0x7f)
}

// textKey is a text key as -f, -d and -i make it: folded to upper case,
// without the bytes they ignore.
func textKey(s string, f keyFlags) string {
	if !f.fold && !f.dict && !f.nonprint {
		return s
	}
	b := make([]byte, 0, len(s))
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !keepForText(c, f) {
			continue
		}
		if f.fold && c >= 'a' && c <= 'z' {
			c -= 'a' - 'A'
		}
		b = append(b, c)
	}
	return string(b)
}

// parsePosRange reads one item of a cut LIST: N, N-, -M or N-M.
func parsePosRange(item string, fields bool) (posRange, error) {
	lo, hi, isRange := strings.Cut(item, "-")
	if !isRange {
		hi = lo
	}
	if isRange && lo == "" && hi == "" {
		return posRange{}, errNoEndpoint
	}
	r := posRange{lo: 1, hi: maxPos}
	var err error
	if lo != "" || !isRange {
		if r.lo, err = parsePosition(lo, fields); err != nil {
			return posRange{}, err
		}
	}
	if hi != "" {
		if r.hi, err = parsePosition(hi, fields); err != nil {
			return posRange{}, err
		}
	}
	if r.hi < r.lo {
		return posRange{}, errDecreasingRange
	}
	return r, nil
}

// parsePosition is one number of a cut LIST, counted from 1; one too large
// for an int is as good as the end.
func parsePosition(s string, fields bool) (int, error) {
	if s != "" && digitRun(s) != len(s) {
		return 0, listError{fields: fields, value: s}
	}
	if n := atoiSaturating(s); s != "" && n > 0 {
		return n, nil
	}
	return 0, listError{fields: fields}
}

// parseList reads a cut LIST (items separated by commas or blanks) into
// sorted, merged ranges.
func parseList(list string, fields bool) ([]posRange, error) {
	items := strings.Split(strings.Map(func(r rune) rune {
		if r == ' ' || r == '\t' {
			return ','
		}
		return r
	}, list), ",")
	ranges := make([]posRange, 0, len(items))
	for _, it := range items {
		r, err := parsePosRange(it, fields)
		if err != nil {
			return nil, err
		}
		ranges = append(ranges, r)
	}
	return mergeRanges(ranges), nil
}

// mergeRanges is ranges sorted, with overlapping or touching ones joined.
func mergeRanges(ranges []posRange) []posRange {
	sorted := append([]posRange(nil), ranges...)
	slices.SortFunc(sorted, func(a, b posRange) int { return compareInts(a.lo, b.lo) })
	var out []posRange
	for _, r := range sorted {
		if n := len(out); n > 0 && rangesTouch(out[n-1], r) {
			out[n-1].hi = max(out[n-1].hi, r.hi)
			continue
		}
		out = append(out, r)
	}
	return out
}

// rangesTouch is whether b, starting no earlier than a, overlaps a or
// follows it directly.
func rangesTouch(a, b posRange) bool { return a.hi == maxPos || b.lo <= a.hi+1 }

// complementRanges is every position sorted, merged ranges leave out.
func complementRanges(ranges []posRange) []posRange {
	var out []posRange
	next := 1
	for _, r := range ranges {
		if r.lo > next {
			out = append(out, posRange{next, r.lo - 1})
		}
		if r.hi == maxPos {
			return out
		}
		next = r.hi + 1
	}
	return append(out, posRange{next, maxPos})
}

// inRanges is whether position pos lies in one of ranges.
func inRanges(ranges []posRange, pos int) bool {
	for _, r := range ranges {
		if pos >= r.lo && pos <= r.hi {
			return true
		}
	}
	return false
}

// skipFieldsAndChars is line without its first n fields (blanks then
// non-blanks) and then its next chars bytes: what uniq -f and -s skip.
func skipFieldsAndChars(line string, n, chars int) string {
	i := 0
	for ; n > 0 && i < len(line); n-- {
		i = skipBlanks(line, i)
		for i < len(line) && !isBlank(line[i]) {
			i++
		}
	}
	return line[i+min(chars, len(line)-i):]
}

// uniqKey is the part of line uniq compares, after -f, -s and -w.
func uniqKey(line string, o uniqOptions) string {
	k := skipFieldsAndChars(line, o.skipFields, o.skipChars)
	if o.width > 0 && len(k) > o.width {
		k = k[:o.width]
	}
	return k
}

// parseDelimList reads paste -d's LIST into its delimiters, each one
// character or (for \0) none.
func parseDelimList(list string) ([]string, error) {
	var out []string
	for i := 0; i < len(list); i++ {
		if list[i] != '\\' {
			out = append(out, list[i:i+1])
			continue
		}
		if i+1 == len(list) {
			return nil, trailingBackslashError(list)
		}
		i++
		if d, ok := delimEscapes[list[i]]; ok {
			out = append(out, d)
		} else {
			out = append(out, list[i:i+1])
		}
	}
	if len(out) == 0 {
		out = []string{""}
	}
	return out, nil
}

// parseSize reads split -b's SIZE: a number and an optional multiplier
// (K, KiB, KB, M …); none that is zero, negative or overflows.
func parseSize(s string) (int64, error) {
	n := digitRun(s)
	mult, ok := sizeSuffixes[s[n:]]
	v, err := strconv.ParseInt(s[:n], 10, 64)
	if !ok || err != nil || v <= 0 || v > math.MaxInt64/mult {
		return 0, invalidValueError{"number of bytes", s}
	}
	return v * mult, nil
}

// parseCount reads a positive decimal count (split -l, -a).
func parseCount(s, what string) (int64, error) {
	v, err := strconv.ParseInt(s, 10, 64)
	if err != nil || v <= 0 || digitRun(s) != len(s) {
		return 0, invalidValueError{what, s}
	}
	return v, nil
}

// parseRange reads shuf -i's LO-HI; HI may be LO-1, an empty range.
func parseRange(s string) (rangeItems, error) {
	lo, hi, ok := strings.Cut(s, "-")
	l, err1 := strconv.ParseUint(lo, 10, 64)
	h, err2 := strconv.ParseUint(hi, 10, 64)
	if !ok || err1 != nil || err2 != nil || digitRun(lo) != len(lo) || digitRun(hi) != len(hi) {
		return rangeItems{}, invalidValueError{"input range", s}
	}
	if (h < l && h+1 != l) || (l == 0 && h == math.MaxUint64) {
		return rangeItems{}, invalidValueError{"input range", s}
	}
	return rangeItems{lo: l, n: h + 1 - l}, nil
}

// parseJoinField reads one join -o item: 0, or FILE.FIELD with FILE 1 or 2.
func parseJoinField(s string) (joinField, error) {
	if s == "0" {
		return joinField{}, nil
	}
	file, field, ok := strings.Cut(s, ".")
	if !ok || (file != "1" && file != "2") {
		return joinField{}, invalidValueError{"file number in field spec", s}
	}
	n, err := parseCount(field, "field number")
	if err != nil {
		return joinField{}, err
	}
	return joinField{file: int(file[0] - '0'), field: int(n)}, nil
}

// parseJoinFormat reads join -o's LIST, items separated by commas or blanks.
func parseJoinFormat(list string) ([]joinField, error) {
	var out []joinField
	for _, it := range strings.FieldsFunc(list, func(r rune) bool { return r == ',' || r == ' ' || r == '\t' }) {
		f, err := parseJoinField(it)
		if err != nil {
			return nil, err
		}
		out = append(out, f)
	}
	if len(out) == 0 {
		return nil, invalidValueError{"field specification", list}
	}
	return out, nil
}

// splitJoinFields is line's fields for join: split at every tab when one
// is given, else at runs of blanks with leading blanks ignored.
func splitJoinFields(line, tab string) []string {
	if tab != "" {
		return strings.Split(line, tab)
	}
	return strings.FieldsFunc(line, func(r rune) bool { return r == ' ' || r == '\t' })
}

// compareKeysFold orders two join keys, case folded when fold is set.
func compareKeysFold(a, b string, fold bool) int {
	if fold {
		a, b = strings.ToLower(a), strings.ToLower(b)
	}
	return strings.Compare(a, b)
}
