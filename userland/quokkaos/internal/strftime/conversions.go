package strftime

import (
	"strconv"
	"strings"
	"time"
)

// conversions is every conversion letter Format knows.
var conversions = map[byte]conversion{
	'a': textConv{layout: "Mon"}, 'A': textConv{layout: "Monday"}, 'b': textConv{layout: "Jan"},
	'h': textConv{layout: "Jan"}, 'B': textConv{layout: "January"}, 'p': textConv{layout: "PM"},
	'P': textConv{layout: "PM", lower: true}, 'Z': textConv{layout: "MST"},
	'c': compositeConv{"%a %b %e %H:%M:%S %Y"}, 'D': compositeConv{"%m/%d/%y"}, 'x': compositeConv{"%m/%d/%y"},
	'F': compositeConv{"%Y-%m-%d"}, 'r': compositeConv{"%I:%M:%S %p"}, 'R': compositeConv{"%H:%M"},
	'T': compositeConv{"%H:%M:%S"}, 'X': compositeConv{"%H:%M:%S"},
	'Y': numConv{value: func(t time.Time) int64 { return int64(t.Year()) }, width: 4},
	'C': numConv{value: func(t time.Time) int64 { return floorDiv(int64(t.Year()), 100) }, width: 2},
	'y': numConv{value: func(t time.Time) int64 { return floorMod(int64(t.Year()), 100) }, width: 2},
	'G': numConv{value: isoYear, width: 4},
	'g': numConv{value: func(t time.Time) int64 { return floorMod(isoYear(t), 100) }, width: 2},
	'm': numConv{value: func(t time.Time) int64 { return int64(t.Month()) }, width: 2},
	'd': numConv{value: func(t time.Time) int64 { return int64(t.Day()) }, width: 2},
	'e': numConv{value: func(t time.Time) int64 { return int64(t.Day()) }, width: 2, spaces: true},
	'j': numConv{value: func(t time.Time) int64 { return int64(t.YearDay()) }, width: 3},
	'H': numConv{value: func(t time.Time) int64 { return int64(t.Hour()) }, width: 2},
	'k': numConv{value: func(t time.Time) int64 { return int64(t.Hour()) }, width: 2, spaces: true},
	'I': numConv{value: hour12, width: 2},
	'l': numConv{value: hour12, width: 2, spaces: true},
	'M': numConv{value: func(t time.Time) int64 { return int64(t.Minute()) }, width: 2},
	'S': numConv{value: func(t time.Time) int64 { return int64(t.Second()) }, width: 2},
	's': numConv{value: func(t time.Time) int64 { return t.Unix() }, width: 1},
	'u': numConv{value: isoWeekday, width: 1},
	'w': numConv{value: func(t time.Time) int64 { return int64(t.Weekday()) }, width: 1},
	'U': numConv{value: weekFromSunday, width: 2},
	'W': numConv{value: weekFromMonday, width: 2},
	'V': numConv{value: isoWeek, width: 2},
	'N': nanoConv{}, 'z': zoneConv{},
	'n': literalConv{"\n"}, 't': literalConv{"\t"}, '%': literalConv{"%"},
}

// render prints the number with its sign, padded to the field width.
func (c numConv) render(t time.Time, sp spec) string {
	n := c.value(t)
	digits := strconv.FormatInt(n, 10)
	fill := byte('0')
	if c.spaces {
		fill = ' '
	}
	return pad(digits, fieldWidth(sp, c.width), padChar(sp, fill))
}

// render prints the word, its case flags and width applied.
func (c textConv) render(t time.Time, sp spec) string {
	s := t.Format(c.layout)
	if c.lower {
		s = strings.ToLower(s)
	}
	return pad(applyCase(s, sp), fieldWidth(sp, 0), padChar(sp, ' '))
}

// render prints the fixed format, its case flags and width applied.
func (c compositeConv) render(t time.Time, sp spec) string {
	return pad(applyCase(Format(t, c.format), sp), fieldWidth(sp, 0), padChar(sp, ' '))
}

// render prints the numeric zone: +hhmm, +hh:mm, +hh:mm:ss, or with three
// colons only as precise as needed.
func (zoneConv) render(t time.Time, sp spec) string {
	_, offset := t.Zone()
	return pad(zoneOffset(offset, sp.colons), fieldWidth(sp, 0), padChar(sp, ' '))
}

// render prints the nanoseconds as nine digits; a width keeps that many
// of the leading digits (%3N is milliseconds), as GNU date does.
func (nanoConv) render(t time.Time, sp spec) string {
	digits := pad(strconv.Itoa(t.Nanosecond()), 9, '0')
	if sp.width > 0 && sp.width < 9 {
		return digits[:sp.width]
	}
	return pad(digits, sp.width, '0')
}

// render prints the fixed character.
func (c literalConv) render(time.Time, spec) string { return c.text }
