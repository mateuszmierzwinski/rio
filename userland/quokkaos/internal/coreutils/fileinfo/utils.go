package fileinfo

import (
	"errors"
	"fmt"
	"io"
	"io/fs"
	"strconv"
	"strings"
	"syscall"
	"time"
	"unicode"
	"unicode/utf8"
)

// The non-regular file types, character devices before block devices
// (a character device carries both bits).
var fileTypes = []fileType{
	{fs.ModeDir, 'd', 0o040000, "directory"},
	{fs.ModeSymlink, 'l', 0o120000, "symbolic link"},
	{fs.ModeNamedPipe, 'p', 0o010000, "fifo"},
	{fs.ModeSocket, 's', 0o140000, "socket"},
	{fs.ModeCharDevice, 'c', 0o020000, "character special file"},
	{fs.ModeDevice, 'b', 0o060000, "block special file"},
}

// The Unix bits of a regular file and of setuid, setgid and sticky.
const (
	unixRegular = 0o100000
	unixSetuid  = 0o4000
	unixSetgid  = 0o2000
	unixSticky  = 0o1000
)

// rwx is the permission letters in mode-string order.
const rwx = "rwxrwxrwx"

// sixMonths is GNU ls's "recent" horizon: half of a Gregorian year.
const sixMonths = 15778476 * time.Second

// nameChars are mktemp's random characters; 248 is the largest multiple
// of their count below 256, the bound of an unbiased draw from a byte.
const (
	nameChars    = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
	unbiasedTop  = 248
	randomRounds = 64
)

// maxFieldWidth bounds a printf width or precision, so a hostile format
// cannot make stat write gigabytes of padding.
const maxFieldWidth = 1 << 16

// tabSize is the tab stop ls aligns its columns with, as GNU's default.
const tabSize = 8

// minColumnWidth is the narrowest column ls -C considers (a name and two
// spaces).
const minColumnWidth = 3

// pseudoFileSystems are the types df hides unless -a: they hold no data.
var pseudoFileSystems = map[string]bool{
	"proc": true, "sysfs": true, "devtmpfs": true, "devpts": true, "cgroup": true, "cgroup2": true,
	"securityfs": true, "debugfs": true, "tracefs": true, "pstore": true, "bpf": true, "mqueue": true,
	"hugetlbfs": true, "configfs": true, "fusectl": true, "autofs": true, "binfmt_misc": true,
	"rpc_pipefs": true, "efivarfs": true, "selinuxfs": true, "nsfs": true, "rootfs": true,
	"synthfs": true, // minikern's /proc, /sys and /dev
}

// cEscapes are the control characters with a C escape of their own.
var cEscapes = map[rune]string{
	'\a': `\a`, '\b': `\b`, '\f': `\f`, '\n': `\n`, '\r': `\r`, '\t': `\t`, '\v': `\v`,
}

// backslashEscapes are --printf's one-letter escapes and what they stand for.
var backslashEscapes = map[byte]byte{
	'a': '\a', 'b': '\b', 'f': '\f', 'n': '\n', 'r': '\r', 't': '\t', 'v': '\v', '\\': '\\', '"': '"',
}

// strftimeLayouts are the strftime directives ls --time-style takes, as Go
// layouts; %N, %s and %% are handled apart since Go has no layout for them.
var strftimeLayouts = map[byte]string{
	'Y': "2006", 'y': "06", 'm': "01", 'd': "02", 'e': "_2", 'b': "Jan", 'h': "Jan", 'B': "January",
	'a': "Mon", 'A': "Monday", 'H': "15", 'I': "03", 'M': "04", 'S': "05", 'p': "PM", 'Z': "MST",
	'z': "-0700", 'F': "2006-01-02", 'T': "15:04:05", 'R': "15:04", 'D': "01/02/06", 'j': "002",
	'n': "\n", 't': "\t",
}

// GNU's default ls -l dates: a recent file's day and time, an old file's
// day and year (two spaces, so the columns line up).
const (
	styleRecent = "%b %e %H:%M"
	styleOld    = "%b %e  %Y"
)

// namedTimeStyles are ls --time-style's named styles.
var namedTimeStyles = map[string]timeStyle{
	"locale":    {recent: styleRecent, old: styleOld},
	"full-iso":  {recent: "%Y-%m-%d %H:%M:%S.%N %z", old: "%Y-%m-%d %H:%M:%S.%N %z"},
	"long-iso":  {recent: "%Y-%m-%d %H:%M", old: "%Y-%m-%d %H:%M"},
	"iso":       {recent: "%m-%d %H:%M", old: "%Y-%m-%d "},
	"":          {recent: styleRecent, old: styleOld},
	"posix-iso": {recent: styleRecent, old: styleOld},
}

// typeOf is the non-regular type m has; false for a regular file.
func typeOf(m fs.FileMode) (fileType, bool) {
	for _, t := range fileTypes {
		if m&t.bit != 0 {
			return t, true
		}
	}
	return fileType{}, false
}

// modeString is ls -l's ten-character mode: the type letter, then rwx three
// times with setuid, setgid and sticky folded in as s/S and t/T.
func modeString(m fs.FileMode) string {
	b := make([]byte, 10)
	b[0] = '-'
	if t, ok := typeOf(m); ok {
		b[0] = t.letter
	}
	for i := 0; i < 9; i++ {
		b[i+1] = '-'
		if m&(1<<uint(8-i)) != 0 {
			b[i+1] = rwx[i]
		}
	}
	foldSpecial(b, 3, m&fs.ModeSetuid != 0, 's')
	foldSpecial(b, 6, m&fs.ModeSetgid != 0, 's')
	foldSpecial(b, 9, m&fs.ModeSticky != 0, 't')
	return string(b)
}

// foldSpecial writes a set special bit over the execute letter at i: the
// lower-case letter over x, the upper-case one where x is clear.
func foldSpecial(b []byte, i int, on bool, letter byte) {
	if !on {
		return
	}
	if b[i] == '-' {
		letter -= 'a' - 'A'
	}
	b[i] = letter
}

// permBits is m's permission and special bits as Unix numbers them
// (stat's %a).
func permBits(m fs.FileMode) uint32 {
	bits := uint32(m.Perm())
	if m&fs.ModeSetuid != 0 {
		bits |= unixSetuid
	}
	if m&fs.ModeSetgid != 0 {
		bits |= unixSetgid
	}
	if m&fs.ModeSticky != 0 {
		bits |= unixSticky
	}
	return bits
}

// unixMode is m as a Unix st_mode, type bits included (stat's %f).
func unixMode(m fs.FileMode) uint32 {
	if t, ok := typeOf(m); ok {
		return t.unix | permBits(m)
	}
	return unixRegular | permBits(m)
}

// fileTypeName is stat's %F: "regular file", "directory" and so on; an
// empty regular file is "regular empty file", as GNU names it.
func fileTypeName(m fs.FileMode, size int64) string {
	if t, ok := typeOf(m); ok {
		return t.name
	}
	if size == 0 {
		return "regular empty file"
	}
	return "regular file"
}

// indicatorOf is what ls -F (classify) or -p (slash) appends to a name of
// mode m: / for a directory, and with -F @ for a link, | for a fifo, = for
// a socket and * for an executable.
func indicatorOf(m fs.FileMode, style int) string {
	if style == indicatorNone {
		return ""
	}
	if m.IsDir() {
		return "/"
	}
	if style == indicatorSlash {
		return ""
	}
	return classifyMark(m)
}

// classifyMark is -F's mark for anything but a directory.
func classifyMark(m fs.FileMode) string {
	switch {
	case m&fs.ModeSymlink != 0:
		return "@"
	case m&fs.ModeNamedPipe != 0:
		return "|"
	case m&fs.ModeSocket != 0:
		return "="
	case m.IsRegular() && m.Perm()&0o111 != 0:
		return "*"
	}
	return ""
}

// ceilDiv is n/d rounded up; 0 for a zero divisor.
func ceilDiv(n, d uint64) uint64 {
	if d == 0 {
		return 0
	}
	q := n / d
	if n%d != 0 {
		q++
	}
	return q
}

// humanSize is n in GNU's -h form, rounded up: "512", "1.1K", "15K", "2.0M".
// base is 1024, or 1000 for --si (whose kilo is a lower-case k).
func humanSize(n, base uint64) string {
	if base < 2 || n < base {
		return strconv.FormatUint(n, 10)
	}
	letters := "KMGTPE"
	if base == 1000 {
		letters = "kMGTPE"
	}
	unit, power := base, 0
	for n/unit >= base && power < len(letters)-1 {
		unit *= base
		power++
	}
	return scaledSize(n, unit, base, letters, power)
}

// scaledSize is n in units of unit (letters[power]): one decimal below ten,
// a whole number above, moving to the next unit when rounding up reaches it.
func scaledSize(n, unit, base uint64, letters string, power int) string {
	if n/unit < 10 {
		tenths := n/unit*10 + ceilDiv(n%unit*10, unit)
		if tenths < 100 {
			return fmt.Sprintf("%d.%d%c", tenths/10, tenths%10, letters[power])
		}
		return fmt.Sprintf("10%c", letters[power])
	}
	whole := ceilDiv(n, unit)
	if whole >= base && power+1 < len(letters) {
		return fmt.Sprintf("1.0%c", letters[power+1])
	}
	return fmt.Sprintf("%d%c", whole, letters[power])
}

// displayName is a name as ls prints it: as is, with each control
// character (or invalid byte) a '?', or with each one a C escape.
func displayName(name string, quoting int) string {
	if quoting == quoteLiteral {
		return name
	}
	var b strings.Builder
	for i, r := range name {
		if !unsafeRune(name, i, r) && (quoting == quoteHide || (r != '\\' && r != ' ')) {
			b.WriteRune(r)
		} else if quoting == quoteHide {
			b.WriteByte('?')
		} else {
			b.WriteString(escapeRune(name, i, r))
		}
	}
	return b.String()
}

// unsafeRune is whether the rune at name[i] is a control character or a
// byte that is not UTF-8: what a terminal would act on rather than show.
func unsafeRune(name string, i int, r rune) bool {
	if r == utf8.RuneError {
		_, size := utf8.DecodeRuneInString(name[i:])
		return size == 1
	}
	return unicode.IsControl(r)
}

// escapeRune is ls -b's form of the rune at name[i]: \n and its kin, \\,
// "\ " for a space, and three-digit octal for any other byte.
func escapeRune(name string, i int, r rune) string {
	if e, ok := cEscapes[r]; ok {
		return e
	}
	switch r {
	case '\\':
		return `\\`
	case ' ':
		return `\ `
	}
	_, size := utf8.DecodeRuneInString(name[i:])
	return octalBytes(name[i : i+size])
}

// octalBytes is each byte of s as \ooo.
func octalBytes(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		fmt.Fprintf(&b, "\\%03o", s[i])
	}
	return b.String()
}

// baseName is basename's answer: the last component of p without its
// trailing slashes, less suffix when that is not the whole of it.
func baseName(p, suffix string) string {
	trimmed := strings.TrimRight(p, "/")
	if trimmed == "" {
		if p == "" {
			return ""
		}
		return "/"
	}
	base := trimmed[strings.LastIndexByte(trimmed, '/')+1:]
	if suffix != "" && base != suffix {
		base = strings.TrimSuffix(base, suffix)
	}
	return base
}

// dirName is dirname's answer: p without its last component and the
// slashes before it; "." when p has no slash, "/" when only the root is left.
func dirName(p string) string {
	trimmed := strings.TrimRight(p, "/")
	if trimmed == "" {
		if p == "" {
			return "."
		}
		return "/"
	}
	i := strings.LastIndexByte(trimmed, '/')
	if i < 0 {
		return "."
	}
	if dir := strings.TrimRight(trimmed[:i], "/"); dir != "" {
		return dir
	}
	return "/"
}

// joinPath is name inside dir, without doubling a slash dir ends in.
func joinPath(dir, name string) string {
	if strings.HasSuffix(dir, "/") {
		return dir + name
	}
	return dir + "/" + name
}

// splitComponents is p's components, without the empty ones its slashes
// make; "." and ".." are kept for the caller to read.
func splitComponents(p string) []string {
	var out []string
	for _, c := range strings.Split(p, "/") {
		if c != "" {
			out = append(out, c)
		}
	}
	return out
}

// relativePath is target as seen from base; both are absolute and clean.
func relativePath(base, target string) string {
	from, to := splitComponents(base), splitComponents(target)
	common := 0
	for common < len(from) && common < len(to) && from[common] == to[common] {
		common++
	}
	parts := make([]string, 0, len(from)-common+len(to)-common)
	for i := common; i < len(from); i++ {
		parts = append(parts, "..")
	}
	parts = append(parts, to[common:]...)
	if len(parts) == 0 {
		return "."
	}
	return strings.Join(parts, "/")
}

// parseTemplate splits a mktemp template at its run of X's. Without
// --suffix the suffix is what follows the last X; the run must be at least
// three long and the suffix may not hold a slash.
func parseTemplate(t, suffix string, suffixSet bool) (mktempTemplate, error) {
	body := t
	if suffixSet && !strings.HasSuffix(t, "X") {
		return mktempTemplate{}, errSuffixNoX
	}
	if !suffixSet {
		i := strings.LastIndexByte(t, 'X')
		body, suffix = t[:i+1], t[i+1:]
	}
	if strings.ContainsRune(suffix, '/') {
		return mktempTemplate{}, errSuffixSlash
	}
	xs := len(body) - len(strings.TrimRight(body, "X"))
	if xs < 3 {
		return mktempTemplate{}, errTooFewX
	}
	return mktempTemplate{prefix: body[:len(body)-xs], xs: xs, suffix: suffix}, nil
}

// randomChars is n characters from nameChars drawn from r without bias:
// bytes from unbiasedTop up are thrown away. A source that gives nothing
// usable for randomRounds reads is refused rather than read for ever.
func randomChars(r io.Reader, n int) (string, error) {
	out := make([]byte, 0, n)
	buf := make([]byte, n+8)
	for round := 0; len(out) < n; round++ {
		if round == randomRounds {
			return "", errBadRandom
		}
		if _, err := io.ReadFull(r, buf); err != nil {
			return "", err
		}
		out = appendUnbiased(out, buf, n)
	}
	return string(out), nil
}

// appendUnbiased appends to out, up to n, a character for each byte of buf
// below unbiasedTop.
func appendUnbiased(out, buf []byte, n int) []byte {
	for _, c := range buf {
		if len(out) == n {
			break
		}
		if c < unbiasedTop {
			out = append(out, nameChars[int(c)%len(nameChars)])
		}
	}
	return out
}

// versionLess is ls -v's order: digit runs compared as numbers, the rest
// byte by byte; names equal that way fall back to plain order.
func versionLess(a, b string) bool {
	if c := versionCompare(a, b); c != 0 {
		return c < 0
	}
	return a < b
}

// versionCompare compares a and b run by run (digits, or not digits).
func versionCompare(a, b string) int {
	for a != "" && b != "" {
		var x, y string
		x, a = leadingRun(a)
		y, b = leadingRun(b)
		if c := compareRun(x, y); c != 0 {
			return c
		}
	}
	return len(a) - len(b)
}

// leadingRun splits off s's first run of digits, or of non-digits.
func leadingRun(s string) (string, string) {
	digit := isDigit(s[0])
	i := 1
	for i < len(s) && isDigit(s[i]) == digit {
		i++
	}
	return s[:i], s[i:]
}

// isDigit is whether c is an ASCII digit.
func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// compareRun compares two runs: as numbers when both are digits.
func compareRun(x, y string) int {
	if !isDigit(x[0]) || !isDigit(y[0]) {
		return strings.Compare(x, y)
	}
	x, y = strings.TrimLeft(x, "0"), strings.TrimLeft(y, "0")
	if len(x) != len(y) {
		return len(x) - len(y)
	}
	return strings.Compare(x, y)
}

// extensionOf is ls -X's key: name from its last dot on, "" without one.
func extensionOf(name string) string {
	if i := strings.LastIndexByte(name, '.'); i >= 0 {
		return name[i:]
	}
	return ""
}

// isRecent is whether t is within ls's six months before now (and not
// after it): such a date shows its time rather than its year.
func isRecent(t, now time.Time) bool {
	return t.After(now.Add(-sixMonths)) && !t.After(now)
}

// formatStrftime is t written by a strftime format: the directives of
// strftimeLayouts plus %N (nanoseconds), %s (seconds since the epoch) and
// %%. An unknown directive is written as it stands.
func formatStrftime(t time.Time, f string) string {
	var b strings.Builder
	for i := 0; i < len(f); i++ {
		if f[i] != '%' || i+1 == len(f) {
			b.WriteByte(f[i])
			continue
		}
		i++
		b.WriteString(strftimeDirective(t, f[i]))
	}
	return b.String()
}

// strftimeDirective is one directive's text for t.
func strftimeDirective(t time.Time, c byte) string {
	switch c {
	case 'N':
		return fmt.Sprintf("%09d", t.Nanosecond())
	case 's':
		return strconv.FormatInt(t.Unix(), 10)
	case '%':
		return "%"
	}
	if layout, ok := strftimeLayouts[c]; ok {
		return t.Format(layout)
	}
	return "%" + string(c)
}

// parseTimeStyle reads ls --time-style: a named style, posix-STYLE (the
// locale's in the C locale QuokkaOS has), or +FORMAT, whose optional second
// line is the format for recent files.
func parseTimeStyle(s string) (timeStyle, error) {
	if strings.HasPrefix(s, "+") {
		old, recent, two := strings.Cut(s[1:], "\n")
		if !two {
			recent = old
		}
		return timeStyle{recent: recent, old: old}, nil
	}
	if strings.HasPrefix(s, "posix-") {
		s = "locale"
	}
	if st, ok := namedTimeStyles[s]; ok {
		return st, nil
	}
	return timeStyle{}, errInvalidArgument
}

// parseWidth is a positive line width from text; 0 when it is not one.
func parseWidth(s string) int {
	n, err := strconv.Atoi(s)
	if err != nil || n <= 0 {
		return 0
	}
	return n
}

// layoutGrid is GNU ls's column layout for names of the given lengths in a
// line of width: the most columns whose line stays shorter than width,
// each column as wide as its longest name plus two spaces (the last none).
// across fills rows first (-x) rather than columns (-C).
func layoutGrid(lens []int, width int, across bool) gridLayout {
	maxCols := max(1, min(width/minColumnWidth, len(lens)))
	best := gridLayout{cols: 1, widths: columnWidths(lens, 1, across)}
	for cols := 2; cols <= maxCols; cols++ {
		w := columnWidths(lens, cols, across)
		if sumInts(w) < width {
			best = gridLayout{cols: cols, widths: w}
		}
	}
	return best
}

// columnWidths is each column's width when lens are laid out in cols
// columns: at least minColumnWidth, two spaces after all but the last.
func columnWidths(lens []int, cols int, across bool) []int {
	widths := make([]int, cols)
	for i := range widths {
		widths[i] = minColumnWidth
	}
	rows := (len(lens) + cols - 1) / cols
	for i, n := range lens {
		col := i % cols
		if !across {
			col = i / rows
		}
		if col != cols-1 {
			n += 2
		}
		widths[col] = max(widths[col], n)
	}
	return widths
}

// sumInts is the sum of ns.
func sumInts(ns []int) int {
	total := 0
	for _, n := range ns {
		total += n
	}
	return total
}

// indentText is the tabs and spaces that move from column from to column
// to, a tab wherever it reaches a tab stop no further than to, as GNU ls.
func indentText(from, to int) string {
	var b strings.Builder
	for from < to {
		if to/tabSize > (from+1)/tabSize {
			b.WriteByte('\t')
			from += tabSize - from%tabSize
			continue
		}
		b.WriteByte(' ')
		from++
	}
	return b.String()
}

// percentUsed is df's Use%: used out of used plus available, rounded up;
// "-" when both are zero.
func percentUsed(used, avail uint64) string {
	if used+avail == 0 {
		return "-"
	}
	return strconv.FormatUint(ceilDiv(used*100, used+avail), 10) + "%"
}

// isPseudoFS is whether a file system type holds no data (proc, sysfs ...).
func isPseudoFS(fstype string) bool { return pseudoFileSystems[fstype] }

// decodeMountField undoes /proc/mounts' octal escapes (\040 for a space).
func decodeMountField(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] == '\\' && i+3 < len(s) && isOctal(s[i+1:i+4]) {
			n, _ := strconv.ParseUint(s[i+1:i+4], 8, 8)
			b.WriteByte(byte(n))
			i += 3
			continue
		}
		b.WriteByte(s[i])
	}
	return b.String()
}

// isOctal is whether s is all octal digits.
func isOctal(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '7' {
			return false
		}
	}
	return s != ""
}

// parseMounts reads /proc/mounts: source, mount point and type of each
// line with at least those three fields.
func parseMounts(data string) []mountEntry {
	var out []mountEntry
	for _, line := range strings.Split(data, "\n") {
		f := strings.Fields(line)
		if len(f) < 3 {
			continue
		}
		out = append(out, mountEntry{source: decodeMountField(f[0]), target: decodeMountField(f[1]), fstype: f[2]})
	}
	return out
}

// mountOf is the mount holding the absolute path p: the one with the
// longest mount point p is at or below; false when none is.
func mountOf(mounts []mountEntry, p string) (mountEntry, bool) {
	best, found := mountEntry{}, false
	for _, m := range mounts {
		if isUnder(p, m.target) && (!found || len(m.target) >= len(best.target)) {
			best, found = m, true
		}
	}
	return best, found
}

// isUnder is whether p is dir or inside it.
func isUnder(p, dir string) bool {
	return dir == "/" || p == dir || strings.HasPrefix(p, dir+"/")
}

// devMajor is a Linux device number's major part.
func devMajor(dev uint64) uint64 { return (dev>>8)&0xfff | (dev>>32)&0xfffff000 }

// devMinor is a Linux device number's minor part.
func devMinor(dev uint64) uint64 { return dev&0xff | (dev>>12)&0xffffff00 }

// expandEscapes is stat --printf's backslash escapes: \n and its kin,
// \ooo octal and \xHH hex; an unknown escape is kept as it stands.
func expandEscapes(s string) string {
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' || i+1 == len(s) {
			b.WriteByte(s[i])
			continue
		}
		c, used := escapeAt(s[i+1:])
		b.WriteString(c)
		i += used
	}
	return b.String()
}

// escapeAt is the escape at the start of s (just past the backslash) and
// how many bytes of s it took.
func escapeAt(s string) (string, int) {
	if c, ok := backslashEscapes[s[0]]; ok {
		return string(c), 1
	}
	if n := numericPrefix(s, 3, 8); n > 0 && isOctal(s[:1]) {
		v, _ := strconv.ParseUint(s[:n], 8, 8)
		return string([]byte{byte(v)}), n
	}
	if s[0] == 'x' {
		if n := numericPrefix(s[1:], 2, 16); n > 0 {
			v, _ := strconv.ParseUint(s[1:1+n], 16, 8)
			return string([]byte{byte(v)}), n + 1
		}
	}
	return `\` + s[:1], 1
}

// numericPrefix is how many of s's first limit bytes are digits in base.
func numericPrefix(s string, limit, base int) int {
	n := 0
	for n < limit && n < len(s) {
		if _, err := strconv.ParseUint(s[n:n+1], base, 8); err != nil {
			break
		}
		n++
	}
	return n
}

// parseDirective reads a printf directive starting just past its '%' at
// f[i:]: the flags, width and precision, then the conversion — with stat's
// H and L prefixes, "Hd" or "Lr". It returns the next index; the
// conversion is "" when f ends first.
func parseDirective(f string, i int) (fieldSpec, string, int) {
	spec := fieldSpec{prec: -1}
	for ; i < len(f) && strings.IndexByte("-0+ #'", f[i]) >= 0; i++ {
		spec.left = spec.left || f[i] == '-'
		spec.zero = spec.zero || f[i] == '0'
	}
	spec.width, i = readNumber(f, i)
	if i < len(f) && f[i] == '.' {
		spec.prec, i = readNumber(f, i+1)
	}
	if i < len(f) && (f[i] == 'H' || f[i] == 'L') && i+1 < len(f) {
		return spec, f[i : i+2], i + 2
	}
	if i < len(f) {
		return spec, f[i : i+1], i + 1
	}
	return spec, "", i
}

// readNumber reads the decimal digits at f[i:] (0 when none, at most
// maxFieldWidth) and returns the index after them.
func readNumber(f string, i int) (int, int) {
	n := 0
	for ; i < len(f) && isDigit(f[i]); i++ {
		n = min(n*10+int(f[i]-'0'), maxFieldWidth)
	}
	return n, i
}

// padField is v laid out by spec: cut to the precision (text only), then
// padded to the width, on the left unless '-', with zeros for a number
// given '0'.
func padField(v statValue, spec fieldSpec) string {
	text := v.text
	if !v.numeric && spec.prec >= 0 && spec.prec < len(text) {
		text = text[:spec.prec]
	}
	pad := spec.width - utf8.RuneCountInString(text)
	switch {
	case pad <= 0:
		return text
	case spec.left:
		return text + strings.Repeat(" ", pad)
	case spec.zero && v.numeric:
		sign := ""
		if strings.HasPrefix(text, "-") {
			sign = "-"
		}
		return sign + strings.Repeat("0", pad) + text[len(sign):]
	}
	return strings.Repeat(" ", pad) + text
}

// isMissing is whether err says a path, or a directory on it, is not there.
func isMissing(err error) bool {
	return errors.Is(err, fs.ErrNotExist) || errors.Is(err, syscall.ENOTDIR)
}
