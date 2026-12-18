package fileops

import (
	"io/fs"
	"math"
	"path"
	"strconv"
	"strings"
	"time"
)

// defaultUmask is the umask a symbolic mode without a "who" is masked by.
// The System port does not report the process umask, so the usual 022 is
// assumed.
const defaultUmask = 0o022

// The class masks of a Unix mode: each class's rwx bits with its special
// bit (setuid for u, setgid for g, sticky for o).
const (
	classU   = 0o4700
	classG   = 0o2070
	classO   = 0o1007
	allModes = 0o7777
)

// ddUnits are the size suffixes dd's numbers take.
var ddUnits = map[string]int64{
	"": 1, "c": 1, "w": 2, "b": 512,
	"kB": 1000, "K": 1024, "KiB": 1024,
	"MB": 1000 * 1000, "M": 1 << 20, "MiB": 1 << 20,
	"GB": 1000 * 1000 * 1000, "G": 1 << 30, "GiB": 1 << 30,
}

// touchDateLayouts are the absolute forms touch -d reads.
var touchDateLayouts = []string{
	"2006-01-02", "2006-01-02 15:04", "2006-01-02 15:04:05", "2006-01-02T15:04", "2006-01-02T15:04:05",
}

// joinPath is name inside dir, keeping dir as given ("./d" stays "./d/x"),
// as GNU prints the paths it walks.
func joinPath(dir, name string) string {
	if strings.HasSuffix(dir, "/") {
		return dir + name
	}
	return dir + "/" + name
}

// isInside is whether p is dir or lies below it; both are clean and
// absolute.
func isInside(dir, p string) bool {
	if dir == "/" {
		return true
	}
	return p == dir || strings.HasPrefix(p, dir+"/")
}

// isDotOrDotDot is whether a path's last component is "." or "..", which
// rm and rmdir refuse.
func isDotOrDotDot(p string) bool {
	base := baseName(p)
	return base == "." || base == ".."
}

// relPath is the relative path from directory from to to, both clean and
// absolute: what ln -r writes into a link.
func relPath(from, to string) string {
	fromParts, toParts := splitAbs(from), splitAbs(to)
	common := 0
	for common < len(fromParts) && common < len(toParts) && fromParts[common] == toParts[common] {
		common++
	}
	var parts []string
	for range fromParts[common:] {
		parts = append(parts, "..")
	}
	parts = append(parts, toParts[common:]...)
	if len(parts) == 0 {
		return "."
	}
	return strings.Join(parts, "/")
}

// splitAbs is an absolute path's components, none for "/".
func splitAbs(p string) []string {
	p = strings.Trim(path.Clean(p), "/")
	if p == "" {
		return nil
	}
	return strings.Split(p, "/")
}

// toFileMode is a Unix mode's low twelve bits as an fs.FileMode.
func toFileMode(m uint32) fs.FileMode {
	fm := fs.FileMode(m & 0o777)
	if m&0o4000 != 0 {
		fm |= fs.ModeSetuid
	}
	if m&0o2000 != 0 {
		fm |= fs.ModeSetgid
	}
	if m&0o1000 != 0 {
		fm |= fs.ModeSticky
	}
	return fm
}

// fromFileMode is an fs.FileMode's permission and special bits as a Unix
// mode (0..07777).
func fromFileMode(fm fs.FileMode) uint32 {
	m := uint32(fm.Perm())
	if fm&fs.ModeSetuid != 0 {
		m |= 0o4000
	}
	if fm&fs.ModeSetgid != 0 {
		m |= 0o2000
	}
	if fm&fs.ModeSticky != 0 {
		m |= 0o1000
	}
	return m
}

// modeString is a mode as chmod -v prints it: "rwxr-sr-t", with s/S and
// t/T where setuid, setgid and sticky sit over the execute bits.
func modeString(m uint32) string {
	const letters = "rwxrwxrwx"
	b := []byte("---------")
	for i := 0; i < 9; i++ {
		if m&(1<<(8-i)) != 0 {
			b[i] = letters[i]
		}
	}
	setSpecial(b, 2, m&0o4000 != 0, 's')
	setSpecial(b, 5, m&0o2000 != 0, 's')
	setSpecial(b, 8, m&0o1000 != 0, 't')
	return string(b)
}

// setSpecial writes a special bit over an execute position: the lower-case
// letter when execute is set too, the upper-case one when it is not.
func setSpecial(b []byte, i int, on bool, letter byte) {
	if !on {
		return
	}
	if b[i] == '-' {
		letter -= 'a' - 'A'
	}
	b[i] = letter
}

// parseMode reads an octal (up to 07777) or a symbolic mode.
func parseMode(s string) (fileMode, error) {
	if s != "" && strings.Trim(s, "01234567") == "" {
		v, err := strconv.ParseUint(s, 8, 32)
		if err != nil || v > allModes {
			return fileMode{}, errBadMode
		}
		return fileMode{octal: true, value: uint32(v), original: s}, nil
	}
	var clauses []modeClause
	for _, part := range strings.Split(s, ",") {
		c, err := parseClause(part)
		if err != nil {
			return fileMode{}, err
		}
		clauses = append(clauses, c)
	}
	return fileMode{clauses: clauses, original: s}, nil
}

// parseClause reads one symbolic clause: [ugoa]* then one or more
// operators, each followed by [rwxXst]* or one of u, g, o.
func parseClause(s string) (modeClause, error) {
	var c modeClause
	i := 0
	for ; i < len(s) && strings.IndexByte("ugoa", s[i]) >= 0; i++ {
		c.who |= whoMask(s[i])
	}
	if i == len(s) {
		return modeClause{}, errBadMode
	}
	for i < len(s) {
		a, next, err := parseAction(s, i)
		if err != nil {
			return modeClause{}, err
		}
		c.actions, i = append(c.actions, a), next
	}
	return c, nil
}

// whoMask is the bits a who letter (u, g, o, a) stands for.
func whoMask(c byte) uint32 {
	switch c {
	case 'u':
		return classU
	case 'g':
		return classG
	case 'o':
		return classO
	}
	return allModes
}

// parseAction reads one operator at s[i] with its permission letters, and
// returns where the next operator starts.
func parseAction(s string, i int) (modeAction, int, error) {
	if strings.IndexByte("+-=", s[i]) < 0 {
		return modeAction{}, 0, errBadMode
	}
	a := modeAction{op: s[i]}
	i++
	if i < len(s) && strings.IndexByte("ugo", s[i]) >= 0 {
		a.copyFrom = s[i]
		return a, i + 1, nil
	}
	for ; i < len(s) && strings.IndexByte("+-=", s[i]) < 0; i++ {
		bits, cond, ok := permLetter(s[i])
		if !ok {
			return modeAction{}, 0, errBadMode
		}
		a.bits |= bits
		a.condX = a.condX || cond
	}
	return a, i, nil
}

// permLetter is the bits one of rwxXst sets in every class; X is reported
// as a condition, decided against the file.
func permLetter(c byte) (uint32, bool, bool) {
	switch c {
	case 'r':
		return 0o444, false, true
	case 'w':
		return 0o222, false, true
	case 'x':
		return 0o111, false, true
	case 'X':
		return 0, true, true
	case 's':
		return 0o6000, false, true
	case 't':
		return 0o1000, false, true
	}
	return 0, false, false
}

// applyMode is mode after m: an octal mode replaces it, a symbolic one is
// applied clause by clause. isDir decides X; umask masks the clauses that
// name no class.
func applyMode(m fileMode, mode uint32, isDir bool, umask uint32) uint32 {
	if m.octal {
		return m.value
	}
	for _, c := range m.clauses {
		for _, a := range c.actions {
			mode = applyAction(c.who, a, mode, isDir, umask)
		}
	}
	return mode
}

// applyAction is one operator applied to mode.
func applyAction(who uint32, a modeAction, mode uint32, isDir bool, umask uint32) uint32 {
	affected := who
	if who == 0 {
		affected = allModes &^ umask
	}
	value := actionBits(a, mode, isDir) & affected
	switch a.op {
	case '+':
		return mode | value
	case '-':
		return mode &^ value
	}
	cleared := who
	if who == 0 {
		cleared = allModes
	}
	return mode&^cleared | value
}

// actionBits is the bits an action names before they are limited to its
// classes: its letters, X when it applies, or the copied class.
func actionBits(a modeAction, mode uint32, isDir bool) uint32 {
	if a.copyFrom != 0 {
		shift := uint(strings.IndexByte("ogu", a.copyFrom)) * 3
		rwx := (mode >> shift) & 7
		return rwx<<6 | rwx<<3 | rwx
	}
	bits := a.bits
	if a.condX && (isDir || mode&0o111 != 0) {
		bits |= 0o111
	}
	return bits
}

// parseDDSize reads a dd number: digits with an optional unit suffix, or
// several such multiplied with "x" (2x512).
func parseDDSize(s string) (int64, error) {
	total := int64(1)
	for _, factor := range strings.Split(s, "x") {
		n, err := parseDDFactor(factor)
		if err != nil || (n != 0 && total > math.MaxInt64/n) {
			return 0, errBadNumber
		}
		total *= n
	}
	return total, nil
}

// parseDDFactor reads one number with its unit suffix.
func parseDDFactor(s string) (int64, error) {
	digits := strings.TrimRight(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ")
	unit, ok := ddUnits[s[len(digits):]]
	if !ok || digits == "" {
		return 0, errBadNumber
	}
	n, err := strconv.ParseInt(digits, 10, 64)
	if err != nil || n < 0 || (n != 0 && n > math.MaxInt64/unit) {
		return 0, errBadNumber
	}
	return n * unit, nil
}

// parseConv reads dd's conv= list.
func parseConv(s string, c ddConv) (ddConv, error) {
	flags := map[string]*bool{"notrunc": &c.notrunc, "ucase": &c.ucase, "lcase": &c.lcase, "sync": &c.sync,
		"noerror": &c.noerror}
	for _, word := range strings.Split(s, ",") {
		p, ok := flags[word]
		if !ok {
			return ddConv{}, errBadConv
		}
		*p = true
	}
	if c.ucase && c.lcase {
		return ddConv{}, errCaseConflict
	}
	return c, nil
}

// parseStatusLevel checks dd's status= value.
func parseStatusLevel(s string) (string, error) {
	switch s {
	case "none", "noxfer", "progress", "default":
		return s, nil
	}
	return "", errBadStatus
}

// parseTouchStamp reads touch -t's [[CC]YY]MMDDhhmm[.ss] in loc; a year
// left out is now's.
func parseTouchStamp(s string, now time.Time) (time.Time, error) {
	main, secs, hasSecs := strings.Cut(s, ".")
	if !allDigits(main) || (hasSecs && (len(secs) != 2 || !allDigits(secs))) {
		return time.Time{}, errBadDate
	}
	year, rest, err := stampYear(main, now.Year())
	if err != nil {
		return time.Time{}, err
	}
	sec := 0
	if hasSecs {
		sec, _ = strconv.Atoi(secs)
	}
	f := func(i int) int { n, _ := strconv.Atoi(rest[i : i+2]); return n }
	t := time.Date(year, time.Month(f(0)), f(2), f(4), f(6), sec, 0, now.Location())
	if int(t.Month()) != f(0) || t.Day() != f(2) || t.Hour() != f(4) || t.Minute() != f(6) || t.Second() != sec {
		return time.Time{}, errBadDate
	}
	return t, nil
}

// stampYear splits the year off touch -t's digits: four digits (CCYY),
// two (YY: 69..99 are 19YY, the rest 20YY) or none (this year).
func stampYear(digits string, thisYear int) (int, string, error) {
	switch len(digits) {
	case 8:
		return thisYear, digits, nil
	case 10:
		yy, _ := strconv.Atoi(digits[:2])
		if yy >= 69 {
			return 1900 + yy, digits[2:], nil
		}
		return 2000 + yy, digits[2:], nil
	case 12:
		y, _ := strconv.Atoi(digits[:4])
		return y, digits[4:], nil
	}
	return 0, "", errBadDate
}

// allDigits is whether s is one or more ASCII digits.
func allDigits(s string) bool {
	return s != "" && strings.Trim(s, "0123456789") == ""
}

// parseTouchDate reads touch -d's forms: "now", @epoch[.frac], YYYY-MM-DD
// and YYYY-MM-DD HH:MM[:SS] (or with a T), in now's location.
func parseTouchDate(s string, now time.Time) (time.Time, error) {
	s = strings.TrimSpace(s)
	if s == "now" {
		return now, nil
	}
	if epoch, ok := strings.CutPrefix(s, "@"); ok {
		return parseEpoch(epoch)
	}
	for _, layout := range touchDateLayouts {
		if t, err := time.ParseInLocation(layout, s, now.Location()); err == nil {
			return t, nil
		}
	}
	return time.Time{}, errBadDate
}

// parseEpoch reads seconds since 1970, with an optional fraction.
func parseEpoch(s string) (time.Time, error) {
	whole, frac, _ := strings.Cut(s, ".")
	sec, err := strconv.ParseInt(whole, 10, 64)
	if err != nil || (frac != "" && !allDigits(frac)) {
		return time.Time{}, errBadDate
	}
	nsec := int64(0)
	if frac != "" {
		frac = (frac + "000000000")[:9]
		nsec, _ = strconv.ParseInt(frac, 10, 64)
	}
	return time.Unix(sec, nsec), nil
}

// splitOwnerSpec splits chown's user[:group]; hasSep reports the colon,
// so "user:" (the user's login group) differs from "user".
func splitOwnerSpec(spec string) (user, group string, hasSep bool) {
	user, group, hasSep = strings.Cut(spec, ":")
	return user, group, hasSep
}

// parsePreserve reads cp's --preserve list: mode, ownership, timestamps,
// all; links, context and xattr are accepted and have no effect here.
func parsePreserve(list string, p preserveSet) (preserveSet, error) {
	for _, word := range strings.Split(list, ",") {
		switch word {
		case "mode":
			p.mode = true
		case "ownership":
			p.owner = true
		case "timestamps":
			p.times = true
		case "all":
			p = preserveSet{mode: true, owner: true, times: true}
		case "links", "context", "xattr":
		default:
			return preserveSet{}, errBadPreserve
		}
	}
	return p, nil
}

// expandBarePreserve turns a bare --preserve, which the flag package
// cannot take without a value, into its default list.
func expandBarePreserve(args []string) []string {
	out := make([]string, 0, len(args))
	for i, a := range args {
		if a == "--" {
			return append(out, args[i:]...)
		}
		if a == "--preserve" || a == "-preserve" {
			a = "--preserve=mode,ownership,timestamps"
		}
		out = append(out, a)
	}
	return out
}

// takeDashMode takes the first argument that is a mode starting with "-"
// (chmod -w f), which the option parser would refuse as an option.
func takeDashMode(args []string) (string, []string) {
	for i, a := range args {
		if a == "--" {
			break
		}
		if len(a) > 1 && a[0] == '-' && a[1] != '-' && strings.Trim(a, "rwxXstugoa+-=,01234567") == "" {
			rest := append(append([]string(nil), args[:i]...), args[i+1:]...)
			return a, rest
		}
	}
	return "", args
}

// humanSize is n scaled as GNU dd prints it, "1.5 MB" or "1.0 KiB" (base
// 1000 or 1024): one decimal below ten, whole numbers above. prefixed is
// false when n is below one unit, so no prefix was needed.
func humanSize(n float64, base float64) (string, bool) {
	prefixes := []string{"k", "M", "G", "T", "P", "E"}
	infix := ""
	if base == 1024 {
		prefixes, infix = []string{"K", "M", "G", "T", "P", "E"}, "i"
	}
	if n < base {
		return strconv.FormatFloat(math.Round(n), 'f', 0, 64) + " B", false
	}
	unit := -1
	for n >= base && unit < len(prefixes)-1 {
		n, unit = n/base, unit+1
	}
	return scaledNumber(n) + " " + prefixes[unit] + infix + "B", true
}

// scaledNumber is a scaled value: one decimal below ten, whole above.
func scaledNumber(v float64) string {
	if r := math.Round(v*10) / 10; r < 10 {
		return strconv.FormatFloat(r, 'f', 1, 64)
	}
	return strconv.FormatFloat(math.Round(v), 'f', 0, 64)
}

// formatSeconds is a duration as C's %g prints it.
func formatSeconds(s float64) string {
	return strconv.FormatFloat(s, 'g', 6, 64)
}

// caseConvert is block with ASCII letters upper- or lower-cased in place,
// as dd's conv=ucase and lcase do.
func caseConvert(block []byte, upper, lower bool) {
	for i, c := range block {
		switch {
		case upper && c >= 'a' && c <= 'z':
			block[i] = c - 'a' + 'A'
		case lower && c >= 'A' && c <= 'Z':
			block[i] = c - 'A' + 'a'
		}
	}
}

// pathPrefixes is each leading part of p as written: "a/b/c" is "a",
// "a/b", "a/b/c"; "/x/y" is "/x", "/x/y".
func pathPrefixes(p string) []string {
	var out []string
	for i := 1; i <= len(p); i++ {
		if (i == len(p) || p[i] == '/') && p[i-1] != '/' {
			out = append(out, p[:i])
		}
	}
	return out
}

// baseName is a path's last component, trailing slashes ignored; "/" for
// the root itself.
func baseName(p string) string {
	trimmed := strings.TrimRight(p, "/")
	if trimmed == "" && p != "" {
		return "/"
	}
	return path.Base(trimmed)
}
