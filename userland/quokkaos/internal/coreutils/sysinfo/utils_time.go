package sysinfo

import (
	"math"
	"strconv"
	"strings"
	"time"
)

// maxRelativeCount bounds the N of a relative item ("N days ago"), so no
// sum of them can overflow.
const maxRelativeCount = 1_000_000

// intervalUnits are sleep's suffixes.
var intervalUnits = map[byte]float64{'s': 1, 'm': 60, 'h': 3600, 'd': 86400}

// dateUnits are the units of a relative date item, singular.
var dateUnits = map[string]dateUnit{
	"year": {years: 1}, "month": {months: 1}, "fortnight": {days: 14}, "week": {days: 7}, "day": {days: 1},
	"hour": {secs: 3600}, "minute": {secs: 60}, "min": {secs: 60}, "second": {secs: 1}, "sec": {secs: 1},
}

// dayWords are the words that stand for a day relative to today.
var dayWords = map[string]int{"now": 0, "today": 0, "yesterday": -1, "tomorrow": 1}

// parseInterval reads one of sleep's operands: a non-negative number
// (fractions, exponents and "inf" allowed) and an optional suffix s, m, h
// or d. Anything beyond what a time.Duration holds is the longest one.
func parseInterval(s string) (time.Duration, error) {
	scale := 1.0
	if s != "" {
		if u, ok := intervalUnits[s[len(s)-1]]; ok {
			scale, s = u, s[:len(s)-1]
		}
	}
	v, err := strconv.ParseFloat(s, 64)
	if err != nil || math.IsNaN(v) || v < 0 {
		return 0, errInvalidInterval
	}
	ns := v * scale * float64(time.Second)
	if ns >= math.MaxInt64 {
		return time.Duration(math.MaxInt64), nil
	}
	return time.Duration(ns), nil
}

// addSaturating is a+b for non-negative durations, the longest one when
// the sum would overflow.
func addSaturating(a, b time.Duration) time.Duration {
	if a > math.MaxInt64-b {
		return time.Duration(math.MaxInt64)
	}
	return a + b
}

// normalizeISOFlag rewrites date's -I[FMT] (whose value is optional,
// which the flag package cannot express) as --iso-8601=FMT, "date" when
// FMT is left out.
func normalizeISOFlag(args []string) []string {
	out := make([]string, 0, len(args))
	for i, a := range args {
		switch {
		case a == "--":
			return append(out, args[i:]...)
		case a == "-I" || a == "--iso-8601":
			out = append(out, "--iso-8601=date")
		case strings.HasPrefix(a, "-I"):
			out = append(out, "--iso-8601="+a[2:])
		default:
			out = append(out, a)
		}
	}
	return out
}

// parseDateString reads date -d's STRING relative to now (in now's zone):
// @EPOCH[.frac]; an absolute date YYYY-MM-DD with an optional time
// HH:MM[:SS[.frac]] (or joined by T) and zone (Z, UTC, ±hh:mm, ±hhmm); a
// time alone (today at it); then relative items — now, today, yesterday,
// tomorrow, [+-]N UNIT [ago], next/last UNIT, with UNIT one of year,
// month, fortnight, week, day, hour, min(ute), sec(ond), plural or not.
// An empty string is the start of today. Anything else is refused.
func parseDateString(s string, now time.Time) (time.Time, error) {
	s = strings.ToLower(strings.TrimSpace(s))
	if rest, ok := strings.CutPrefix(s, "@"); ok {
		return parseEpoch(rest, now.Location())
	}
	tokens := strings.Fields(s)
	if len(tokens) == 0 {
		y, m, d := now.Date()
		return time.Date(y, m, d, 0, 0, 0, 0, now.Location()), nil
	}
	base, used, err := parseAbsolute(tokens, now)
	if err != nil {
		return base, err
	}
	rel, err := parseRelative(tokens[used:])
	if err != nil {
		return base, err
	}
	return applyDateUnit(base, rel), nil
}

// parseEpoch reads seconds since the epoch, with an optional fraction.
func parseEpoch(s string, loc *time.Location) (time.Time, error) {
	whole, frac, _ := strings.Cut(s, ".")
	sec, err := strconv.ParseInt(whole, 10, 64)
	if err != nil || strings.Trim(frac, decimalDigits) != "" || abs64(sec) > math.MaxInt64/2 {
		return time.Time{}, errInvalidDate
	}
	ns := fractionNanos(frac)
	if strings.HasPrefix(whole, "-") {
		ns = -ns
	}
	return time.Unix(sec, ns).In(loc), nil
}

// fractionNanos is a decimal fraction's digits as nanoseconds; digits
// past the ninth are dropped.
func fractionNanos(digits string) int64 {
	digits = (digits + "000000000")[:9]
	ns, _ := strconv.ParseInt(digits, 10, 64)
	return ns
}

// parseAbsolute reads the absolute date (and time and zone) that may
// start tokens, and returns it with how many tokens it took; with none it
// is now and 0.
func parseAbsolute(tokens []string, now time.Time) (time.Time, int, error) {
	datePart, clockPart, joined := strings.Cut(tokens[0], "t")
	y, mo, d, isDate := parseYMD(datePart)
	if !isDate {
		if c, loc, ok := parseClockZone(tokens[0], now.Location()); ok {
			y, mo, d := now.Date()
			t, err := dateFromFields(y, int(mo), d, c, loc)
			return t, 1, err
		}
		return now, 0, nil
	}
	used, c, loc := 1, clockTime{}, now.Location()
	switch {
	case joined:
		var ok bool
		if c, loc, ok = parseClockZone(clockPart, loc); !ok {
			return now, 0, errInvalidDate
		}
	case len(tokens) > 1:
		c, loc, used = clockAfterDate(tokens[1:], loc)
	}
	t, err := dateFromFields(y, mo, d, c, loc)
	return t, used, err
}

// clockAfterDate reads an optional time (and zone) following a date token,
// and how many tokens in all the date and they took.
func clockAfterDate(rest []string, loc *time.Location) (clockTime, *time.Location, int) {
	c, cl, ok := parseClockZone(rest[0], loc)
	if !ok {
		return clockTime{}, loc, 1
	}
	if len(rest) > 1 {
		if zl, isZone := parseZone(rest[1], true); isZone {
			return c, zl, 3
		}
	}
	return c, cl, 2
}

// parseYMD reads YYYY-MM-DD.
func parseYMD(s string) (int, int, int, bool) {
	parts := strings.Split(s, "-")
	if len(parts) != 3 {
		return 0, 0, 0, false
	}
	y, e1 := strictAtoi(parts[0], 1, 4)
	m, e2 := strictAtoi(parts[1], 1, 2)
	d, e3 := strictAtoi(parts[2], 1, 2)
	return y, m, d, e1 == nil && e2 == nil && e3 == nil
}

// parseClockZone reads HH:MM[:SS[.frac]] with an optional zone joined to
// it (10:00z, 10:00+05:30); the zone is loc when none is.
func parseClockZone(s string, loc *time.Location) (clockTime, *time.Location, bool) {
	clock, zone := s, ""
	if i := strings.IndexAny(s, "z+-u"); i > 0 {
		clock, zone = s[:i], s[i:]
	}
	c, ok := parseClock(clock)
	if !ok {
		return c, loc, false
	}
	if zone == "" {
		return c, loc, true
	}
	zl, ok := parseZone(zone, false)
	return c, zl, ok
}

// parseClock reads HH:MM[:SS[.frac]] (a comma may stand for the point).
func parseClock(s string) (clockTime, bool) {
	parts := strings.Split(s, ":")
	if len(parts) < 2 || len(parts) > 3 {
		return clockTime{}, false
	}
	var c clockTime
	var e1, e2, e3 error
	c.hour, e1 = strictAtoi(parts[0], 1, 2)
	c.min, e2 = strictAtoi(parts[1], 2, 2)
	if len(parts) == 3 {
		sec, frac, _ := strings.Cut(strings.Replace(parts[2], ",", ".", 1), ".")
		c.sec, e3 = strictAtoi(sec, 2, 2)
		if strings.Trim(frac, decimalDigits) != "" {
			return c, false
		}
		c.nsec = int(fractionNanos(frac))
	}
	ok := e1 == nil && e2 == nil && e3 == nil && c.hour < 24 && c.min < 60 && c.sec < 60
	return c, ok
}

// parseZone reads a zone: Z, UTC, GMT, or a numeric offset ±hh:mm, ±hhmm
// (and, unless standalone, ±hh). A standalone token must be a whole
// offset, so "+3 days" is not read as one.
func parseZone(s string, standalone bool) (*time.Location, bool) {
	switch s {
	case "z", "utc", "gmt", "ut":
		return time.UTC, true
	}
	if len(s) < 3 || (s[0] != '+' && s[0] != '-') {
		return nil, false
	}
	digits := strings.Replace(s[1:], ":", "", 1)
	if len(digits) != 4 && (standalone || len(digits) != 2) {
		return nil, false
	}
	h, e1 := strictAtoi(digits[:2], 2, 2)
	m, e2 := strictAtoi((digits + "00")[2:4], 2, 2)
	if e1 != nil || e2 != nil || h > 24 || m > 59 {
		return nil, false
	}
	offset := h*3600 + m*60
	if s[0] == '-' {
		offset = -offset
	}
	return time.FixedZone("", offset), true
}

// parseRelative reads the relative items, summed; "ago" turns the item
// before it round.
func parseRelative(tokens []string) (dateUnit, error) {
	var total, last dateUnit
	for i := 0; i < len(tokens); i++ {
		tok := tokens[i]
		if tok == "ago" {
			total, last = addUnits(total, scaleUnit(last, -2)), scaleUnit(last, -1)
			continue
		}
		item, used, err := relativeItem(tok, tokens[i+1:])
		if err != nil {
			return total, err
		}
		total, last = addUnits(total, item), item
		i += used
	}
	return total, nil
}

// relativeItem reads one relative item starting at tok — a day word, a
// unit alone, or a count (N, +N, -N, next, last, this) with its unit,
// joined ("3days") or as the next token — and how many more tokens it took.
func relativeItem(tok string, rest []string) (dateUnit, int, error) {
	if days, ok := dayWords[tok]; ok {
		return dateUnit{days: days}, 0, nil
	}
	if u, ok := lookupDateUnit(tok); ok {
		return u, 0, nil
	}
	n, unitWord, ok := splitCount(tok)
	if !ok {
		return dateUnit{}, 0, errInvalidDate
	}
	used := 0
	if unitWord == "" && len(rest) > 0 {
		unitWord, used = rest[0], 1
	}
	u, ok := lookupDateUnit(unitWord)
	if !ok {
		return dateUnit{}, 0, errInvalidDate
	}
	return scaleUnit(u, n), used, nil
}

// splitCount reads a relative item's count — digits with an optional
// sign, or next (1), last (-1), this (0) — and any unit joined to it.
func splitCount(tok string) (int, string, bool) {
	switch tok {
	case "next":
		return 1, "", true
	case "last":
		return -1, "", true
	case "this":
		return 0, "", true
	}
	end := len(tok) - len(strings.TrimLeft(strings.TrimLeft(tok, "+-"), decimalDigits))
	n, err := strconv.Atoi(strings.TrimPrefix(tok[:end], "+"))
	if err != nil || abs64(int64(n)) > maxRelativeCount {
		return 0, "", false
	}
	return n, tok[end:], true
}

// lookupDateUnit is a unit by its name, singular or plural.
func lookupDateUnit(word string) (dateUnit, bool) {
	if u, ok := dateUnits[word]; ok {
		return u, true
	}
	u, ok := dateUnits[strings.TrimSuffix(word, "s")]
	return u, ok
}

// scaleUnit is u taken n times.
func scaleUnit(u dateUnit, n int) dateUnit {
	return dateUnit{years: u.years * n, months: u.months * n, days: u.days * n, secs: u.secs * int64(n)}
}

// addUnits is a and b summed.
func addUnits(a, b dateUnit) dateUnit {
	return dateUnit{years: a.years + b.years, months: a.months + b.months, days: a.days + b.days, secs: a.secs + b.secs}
}

// applyDateUnit moves t by u: the calendar parts first, then the seconds
// as absolute time, as GNU's date applies relative items.
func applyDateUnit(t time.Time, u dateUnit) time.Time {
	t = t.AddDate(u.years, u.months, u.days)
	return time.Unix(t.Unix()+u.secs, int64(t.Nanosecond())).In(t.Location())
}

// parseSetOperand reads date's MMDDhhmm[[CC]YY][.ss] operand, in now's
// zone and, without a year, now's year. A two-digit year 69 to 99 is in
// the 1900s, 00 to 68 in the 2000s, as POSIX says.
func parseSetOperand(s string, now time.Time) (time.Time, error) {
	main, sec, hasSec := strings.Cut(s, ".")
	if len(main) != 8 && len(main) != 10 && len(main) != 12 || strings.Trim(main, decimalDigits) != "" {
		return time.Time{}, errInvalidDate
	}
	f := [4]int{}
	for i := range f {
		f[i], _ = strconv.Atoi(main[2*i : 2*i+2])
	}
	year, err := operandYear(main[8:], now.Year())
	c := clockTime{hour: f[2], min: f[3]}
	if err == nil && hasSec {
		c.sec, err = strictAtoi(sec, 2, 2)
	}
	if err != nil {
		return time.Time{}, errInvalidDate
	}
	return dateFromFields(year, f[0], f[1], c, now.Location())
}

// operandYear is the set operand's year: current when absent, YY by the
// POSIX pivot, CCYY as written.
func operandYear(digits string, current int) (int, error) {
	y, err := strconv.Atoi(digits)
	switch {
	case digits == "":
		return current, nil
	case len(digits) == 2 && y >= 69:
		return 1900 + y, err
	case len(digits) == 2:
		return 2000 + y, err
	}
	return y, err
}

// dateFromFields is the time those fields name; a field out of range
// (February 30, month 13) is an invalid date rather than wrapped over.
func dateFromFields(y, mo, d int, c clockTime, loc *time.Location) (time.Time, error) {
	t := time.Date(y, time.Month(mo), d, c.hour, c.min, c.sec, c.nsec, loc)
	if t.Year() != y || int(t.Month()) != mo || t.Day() != d || c.hour > 23 || c.min > 59 || c.sec > 59 {
		return time.Time{}, errInvalidDate
	}
	return t, nil
}

// strictAtoi reads s as an unsigned decimal of minLen to maxLen digits.
func strictAtoi(s string, minLen, maxLen int) (int, error) {
	if len(s) < minLen || len(s) > maxLen || strings.Trim(s, decimalDigits) != "" {
		return 0, errInvalidNumber
	}
	return strconv.Atoi(s)
}

// abs64 is |n| (math.MaxInt64 for the most negative, which has none).
func abs64(n int64) int64 {
	switch {
	case n == math.MinInt64:
		return math.MaxInt64
	case n < 0:
		return -n
	}
	return n
}
