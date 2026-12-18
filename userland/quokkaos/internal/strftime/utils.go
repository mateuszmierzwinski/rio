package strftime

import (
	"fmt"
	"strings"
	"time"
)

// pad is s widened to width with fill on the left; zeros go after a sign.
func pad(s string, width int, fill byte) string {
	if len(s) >= width {
		return s
	}
	fillText := strings.Repeat(string(fill), width-len(s))
	if fill == '0' && s != "" && (s[0] == '-' || s[0] == '+') {
		return s[:1] + fillText + s[1:]
	}
	return fillText + s
}

// padChar is the fill character the flags ask for, def when they ask for
// none.
func padChar(sp spec, def byte) byte {
	switch sp.pad {
	case '_':
		return ' '
	case '0':
		return '0'
	}
	return def
}

// fieldWidth is the width the spec asks for, def without one; none at all
// with the - flag.
func fieldWidth(sp spec, def int) int {
	switch {
	case sp.pad == '-':
		return 0
	case sp.width > 0:
		return sp.width
	}
	return def
}

// applyCase is s with ^ (upper case) or # (swapped: an all-capitals word
// lowered, anything else raised) applied.
func applyCase(s string, sp spec) string {
	switch {
	case sp.upper:
		return strings.ToUpper(s)
	case sp.swap && s == strings.ToUpper(s):
		return strings.ToLower(s)
	case sp.swap:
		return strings.ToUpper(s)
	}
	return s
}

// zoneOffset is an offset east of UTC in seconds as %z prints it, with
// colons separating hours, minutes and seconds (3: as few as needed).
func zoneOffset(offset, colons int) string {
	sign := byte('+')
	if offset < 0 {
		sign, offset = '-', -offset
	}
	h, m, s := offset/3600, offset/60%60, offset%60
	switch {
	case colons == 1:
		return fmt.Sprintf("%c%02d:%02d", sign, h, m)
	case colons == 2 || colons == 3 && s != 0:
		return fmt.Sprintf("%c%02d:%02d:%02d", sign, h, m, s)
	case colons == 3 && m != 0:
		return fmt.Sprintf("%c%02d:%02d", sign, h, m)
	case colons == 3:
		return fmt.Sprintf("%c%02d", sign, h)
	}
	return fmt.Sprintf("%c%02d%02d", sign, h, m)
}

// hour12 is the hour on a 12-hour clock, 1 to 12.
func hour12(t time.Time) int64 {
	if h := t.Hour() % 12; h != 0 {
		return int64(h)
	}
	return 12
}

// isoWeekday is the day of the week, Monday 1 to Sunday 7.
func isoWeekday(t time.Time) int64 {
	if t.Weekday() == time.Sunday {
		return 7
	}
	return int64(t.Weekday())
}

// weekFromSunday is %U: the week of the year, weeks starting on Sunday,
// the days before the first Sunday in week 0.
func weekFromSunday(t time.Time) int64 {
	return int64((t.YearDay() - 1 + 7 - int(t.Weekday())) / 7)
}

// weekFromMonday is %W: as %U with weeks starting on Monday.
func weekFromMonday(t time.Time) int64 {
	return int64((t.YearDay() - 1 + 7 - (int(t.Weekday())+6)%7) / 7)
}

// isoWeek is the ISO 8601 week number, 1 to 53.
func isoWeek(t time.Time) int64 {
	_, w := t.ISOWeek()
	return int64(w)
}

// isoYear is the year the ISO 8601 week belongs to.
func isoYear(t time.Time) int64 {
	y, _ := t.ISOWeek()
	return int64(y)
}

// floorDiv is a / b rounded down, so year -1 is in century -1.
func floorDiv(a, b int64) int64 {
	q := a / b
	if a%b != 0 && (a < 0) != (b < 0) {
		q--
	}
	return q
}

// floorMod is a mod b with the sign of b.
func floorMod(a, b int64) int64 {
	return a - floorDiv(a, b)*b
}
