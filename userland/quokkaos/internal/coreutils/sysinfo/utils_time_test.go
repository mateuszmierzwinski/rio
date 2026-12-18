package sysinfo

import (
	"math"
	"reflect"
	"testing"
	"time"
)

// sampleNow is the bench's clock: Tuesday 2026-12-15 12:00:00 UTC.
var sampleNow = time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC)

func TestParseInterval(t *testing.T) {
	good := map[string]time.Duration{"1": time.Second, "0.5": 500 * time.Millisecond, "2m": 2 * time.Minute,
		"1.5h": 90 * time.Minute, "1d": 24 * time.Hour, "0": 0, "1e1s": 10 * time.Second,
		"inf": time.Duration(math.MaxInt64), "1e300d": time.Duration(math.MaxInt64)}
	for in, want := range good {
		if d, err := parseInterval(in); err != nil || d != want {
			t.Errorf("parseInterval(%q) = %v %v, want %v", in, d, err, want)
		}
	}
	for _, in := range []string{"", "s", "-1", "1x", "nan", "1 s", "1ss"} {
		if _, err := parseInterval(in); err == nil {
			t.Errorf("parseInterval(%q) accepted", in)
		}
	}
}

func BenchmarkParseInterval(b *testing.B) {
	for b.Loop() {
		_, _ = parseInterval("1.5m")
	}
}

func TestAddSaturating(t *testing.T) {
	if addSaturating(time.Second, time.Second) != 2*time.Second {
		t.Error("ordinary sum")
	}
	if addSaturating(math.MaxInt64-1, 5) != math.MaxInt64 {
		t.Error("overflow not capped")
	}
}

func BenchmarkAddSaturating(b *testing.B) {
	for b.Loop() {
		addSaturating(time.Hour, time.Minute)
	}
}

func TestNormalizeISOFlag(t *testing.T) {
	got := normalizeISOFlag([]string{"-I", "-Ins", "--iso-8601", "-u", "--", "-I"})
	want := []string{"--iso-8601=date", "--iso-8601=ns", "--iso-8601=date", "-u", "--", "-I"}
	if !reflect.DeepEqual(got, want) {
		t.Errorf("%q", got)
	}
	if got := normalizeISOFlag(nil); len(got) != 0 {
		t.Errorf("nothing: %q", got)
	}
}

func BenchmarkNormalizeISOFlag(b *testing.B) {
	args := []string{"-u", "-Iseconds", "+%F"}
	for b.Loop() {
		normalizeISOFlag(args)
	}
}

func TestParseDateString(t *testing.T) {
	cases := map[string]string{
		"@-1.5":                    "1969-12-31T23:59:58.5Z",
		"2026-02-28 23:59:59.25":   "2026-02-28T23:59:59.25Z",
		"2026-01-02 03:04 +05:30":  "2026-01-02T03:04:00+05:30",
		"2026-01-02 03:04:05+0100": "2026-01-02T03:04:05+01:00",
		"2026-01-02t03:04:05utc":   "2026-01-02T03:04:05Z",
		"  TOMORROW  ":             "2026-12-16T12:00:00Z",
		"last year":                "2025-12-15T12:00:00Z",
		"1 fortnight 2 days ago":   "2026-12-27T12:00:00Z",
		"+90min":                   "2026-12-15T13:30:00Z",
		"yesterday 3 hours ago":    "2026-12-14T09:00:00Z",
		"2026-01-31 1 month":       "2026-03-03T00:00:00Z",
	}
	for in, want := range cases {
		got, err := parseDateString(in, sampleNow)
		if err != nil || got.Format(time.RFC3339Nano) != want {
			t.Errorf("parseDateString(%q) = %s %v, want %s", in, got.Format(time.RFC3339Nano), err, want)
		}
	}
}

func TestParseDateStringRefuses(t *testing.T) {
	for _, in := range []string{"garbage", "2026-13-01", "2026-02-30", "25:00", "12:60", "@", "@x", "@1.x",
		"3", "3 parsecs", "next", "2026-01-01t", "2026-01-01 10:00 +5 bogus", "99999999 days", "10:00:61",
		"2026-01-01 10:00 nonsense", "10:00+99"} {
		if got, err := parseDateString(in, sampleNow); err == nil {
			t.Errorf("parseDateString(%q) accepted as %v", in, got)
		}
	}
}

func BenchmarkParseDateString(b *testing.B) {
	for b.Loop() {
		_, _ = parseDateString("2026-01-02 03:04:05 3 days ago", sampleNow)
	}
}

func TestParseEpochAndFraction(t *testing.T) {
	if got, err := parseEpoch("1.000000001999", time.UTC); err != nil || got.UnixNano() != 1_000_000_001 {
		t.Errorf("%v %v", got, err)
	}
	if _, err := parseEpoch("9223372036854775807", time.UTC); err == nil {
		t.Error("an epoch beyond time's range accepted")
	}
	if fractionNanos("5") != 500_000_000 || fractionNanos("") != 0 || fractionNanos("1234567891") != 123_456_789 {
		t.Error("fractionNanos")
	}
}

func BenchmarkParseEpoch(b *testing.B) {
	for b.Loop() {
		_, _ = parseEpoch("1796454489.25", time.UTC)
	}
}

func BenchmarkFractionNanos(b *testing.B) {
	for b.Loop() {
		fractionNanos("123")
	}
}

func TestParseAbsolute(t *testing.T) {
	got, used, err := parseAbsolute([]string{"2026-01-02", "03:04", "utc", "ago"}, sampleNow)
	if err != nil || used != 3 || got.Format(time.RFC3339) != "2026-01-02T03:04:00Z" {
		t.Errorf("%v %d %v", got, used, err)
	}
	if got, used, err := parseAbsolute([]string{"3", "days"}, sampleNow); err != nil || used != 0 || !got.Equal(sampleNow) {
		t.Error("no absolute part")
	}
	if _, _, err := parseAbsolute([]string{"2026-01-02tnoon"}, sampleNow); err == nil {
		t.Error("a bad joined time accepted")
	}
}

func BenchmarkParseAbsolute(b *testing.B) {
	tokens := []string{"2026-01-02", "03:04:05"}
	for b.Loop() {
		_, _, _ = parseAbsolute(tokens, sampleNow)
	}
}

func TestClockAfterDate(t *testing.T) {
	if c, loc, used := clockAfterDate([]string{"10:30", "-0200"}, time.UTC); used != 3 || c.hour != 10 || loc == time.UTC {
		t.Error("time and zone")
	}
	if _, loc, used := clockAfterDate([]string{"tomorrow"}, time.UTC); used != 1 || loc != time.UTC {
		t.Error("no time")
	}
}

func BenchmarkClockAfterDate(b *testing.B) {
	rest := []string{"10:30:00", "+0100"}
	for b.Loop() {
		clockAfterDate(rest, time.UTC)
	}
}

func TestParseYMD(t *testing.T) {
	if y, m, d, ok := parseYMD("2026-1-05"); !ok || y != 2026 || m != 1 || d != 5 {
		t.Error("parseYMD")
	}
	for _, s := range []string{"2026-01", "2026-01-01-01", "20266-01-01", "2026-x-01", "2026--01", ""} {
		if _, _, _, ok := parseYMD(s); ok {
			t.Errorf("%q accepted", s)
		}
	}
}

func BenchmarkParseYMD(b *testing.B) {
	for b.Loop() {
		parseYMD("2026-12-15")
	}
}

func TestParseClockZone(t *testing.T) {
	if c, loc, ok := parseClockZone("10:00:05z", time.Local); !ok || c.sec != 5 || loc != time.UTC {
		t.Error("z")
	}
	if _, loc, ok := parseClockZone("10:00-03", time.UTC); !ok || loc.String() == "UTC" {
		t.Error("joined -03")
	}
	for _, s := range []string{"10", "10:00x", "10:00+5", "z"} {
		if _, _, ok := parseClockZone(s, time.UTC); ok {
			t.Errorf("%q accepted", s)
		}
	}
}

func BenchmarkParseClockZone(b *testing.B) {
	for b.Loop() {
		parseClockZone("10:00:00+05:30", time.UTC)
	}
}

func TestParseClock(t *testing.T) {
	if c, ok := parseClock("9:05:07,5"); !ok || c != (clockTime{hour: 9, min: 5, sec: 7, nsec: 500_000_000}) {
		t.Errorf("%+v %v", c, ok)
	}
	for _, s := range []string{"24:00", "10:5", "10:00:60", "1:2:3:4", "aa:bb", "10:00:00.x"} {
		if _, ok := parseClock(s); ok {
			t.Errorf("%q accepted", s)
		}
	}
}

func BenchmarkParseClock(b *testing.B) {
	for b.Loop() {
		parseClock("23:59:59.999")
	}
}

func TestParseZone(t *testing.T) {
	for in, offset := range map[string]int{"z": 0, "gmt": 0, "+0530": 19800, "-01:00": -3600} {
		loc, ok := parseZone(in, true)
		if !ok {
			t.Errorf("%q refused", in)
			continue
		}
		if _, got := sampleNow.In(loc).Zone(); got != offset {
			t.Errorf("%q = %d", in, got)
		}
	}
	if _, ok := parseZone("+05", false); !ok {
		t.Error("+05 joined")
	}
	for _, in := range []string{"+05", "+3", "+2500", "+0060", "05:00", "cet"} {
		if _, ok := parseZone(in, true); ok {
			t.Errorf("%q accepted", in)
		}
	}
}

func BenchmarkParseZone(b *testing.B) {
	for b.Loop() {
		parseZone("+05:30", true)
	}
}

func TestParseRelative(t *testing.T) {
	got, err := parseRelative([]string{"2", "days", "ago", "next", "week", "3hours"})
	if err != nil || got != (dateUnit{days: 5, secs: 3 * 3600}) {
		t.Errorf("%+v %v", got, err)
	}
	if got, err := parseRelative([]string{"ago"}); err != nil || got != (dateUnit{}) {
		t.Error("a lone ago")
	}
	if _, err := parseRelative([]string{"2", "parsecs"}); err == nil {
		t.Error("an unknown unit")
	}
}

func BenchmarkParseRelative(b *testing.B) {
	tokens := []string{"3", "days", "ago"}
	for b.Loop() {
		_, _ = parseRelative(tokens)
	}
}

func TestRelativeItem(t *testing.T) {
	if u, used, err := relativeItem("-2", []string{"weeks"}); err != nil || used != 1 || u.days != -14 {
		t.Error("-2 weeks")
	}
	if u, used, err := relativeItem("month", nil); err != nil || used != 0 || u.months != 1 {
		t.Error("a unit alone")
	}
	if _, _, err := relativeItem("5", nil); err == nil {
		t.Error("a count without a unit")
	}
}

func BenchmarkRelativeItem(b *testing.B) {
	for b.Loop() {
		_, _, _ = relativeItem("3days", nil)
	}
}

func TestSplitCount(t *testing.T) {
	if n, unit, ok := splitCount("+3days"); !ok || n != 3 || unit != "days" {
		t.Error("+3days")
	}
	if n, _, ok := splitCount("last"); !ok || n != -1 {
		t.Error("last")
	}
	for _, s := range []string{"days", "+", "-x", "1000001"} {
		if _, _, ok := splitCount(s); ok {
			t.Errorf("%q accepted", s)
		}
	}
}

func BenchmarkSplitCount(b *testing.B) {
	for b.Loop() {
		splitCount("-12hours")
	}
}

func TestDateUnitHelpers(t *testing.T) {
	if u, ok := lookupDateUnit("minutes"); !ok || u.secs != 60 {
		t.Error("minutes")
	}
	if _, ok := lookupDateUnit("parsec"); ok {
		t.Error("parsec")
	}
	if scaleUnit(dateUnit{days: 2, secs: 3}, -2) != (dateUnit{days: -4, secs: -6}) {
		t.Error("scaleUnit")
	}
	if addUnits(dateUnit{years: 1}, dateUnit{years: 1, months: 2}) != (dateUnit{years: 2, months: 2}) {
		t.Error("addUnits")
	}
	if got := applyDateUnit(sampleNow, dateUnit{months: 1, secs: -3600}); got.Format(time.RFC3339) != "2027-01-15T11:00:00Z" {
		t.Errorf("applyDateUnit: %v", got)
	}
}

func BenchmarkLookupDateUnit(b *testing.B) {
	for b.Loop() {
		lookupDateUnit("hours")
	}
}

func BenchmarkScaleUnit(b *testing.B) {
	for b.Loop() {
		scaleUnit(dateUnit{days: 1}, 3)
	}
}

func BenchmarkAddUnits(b *testing.B) {
	for b.Loop() {
		addUnits(dateUnit{days: 1}, dateUnit{secs: 60})
	}
}

func BenchmarkApplyDateUnit(b *testing.B) {
	for b.Loop() {
		applyDateUnit(sampleNow, dateUnit{days: 3, secs: 60})
	}
}

func TestParseSetOperand(t *testing.T) {
	cases := map[string]string{
		"12251030":        "2026-12-25T10:30:00Z",
		"1225103070":      "1970-12-25T10:30:00Z",
		"1225103068":      "2068-12-25T10:30:00Z",
		"122510302031.45": "2031-12-25T10:30:45Z",
	}
	for in, want := range cases {
		if got, err := parseSetOperand(in, sampleNow); err != nil || got.Format(time.RFC3339) != want {
			t.Errorf("parseSetOperand(%q) = %v %v, want %s", in, got, err, want)
		}
	}
	for _, in := range []string{"1225", "122510301", "13251030", "12321030", "12252530", "12251030.6", "1225x030", "12251030.99"} {
		if _, err := parseSetOperand(in, sampleNow); err == nil {
			t.Errorf("parseSetOperand(%q) accepted", in)
		}
	}
}

func BenchmarkParseSetOperand(b *testing.B) {
	for b.Loop() {
		_, _ = parseSetOperand("122510302031.45", sampleNow)
	}
}

func TestOperandYear(t *testing.T) {
	for digits, want := range map[string]int{"": 2026, "69": 1969, "68": 2068, "1999": 1999} {
		if y, err := operandYear(digits, 2026); err != nil || y != want {
			t.Errorf("%q = %d %v", digits, y, err)
		}
	}
	if _, err := operandYear("x", 2026); err == nil {
		t.Error("x")
	}
}

func BenchmarkOperandYear(b *testing.B) {
	for b.Loop() {
		_, _ = operandYear("70", 2026)
	}
}

func TestDateFromFields(t *testing.T) {
	if _, err := dateFromFields(2028, 2, 29, clockTime{}, time.UTC); err != nil {
		t.Error("a leap day")
	}
	if _, err := dateFromFields(2027, 2, 29, clockTime{}, time.UTC); err == nil {
		t.Error("no leap day in 2027")
	}
	if _, err := dateFromFields(2027, 1, 1, clockTime{hour: 24}, time.UTC); err == nil {
		t.Error("hour 24")
	}
}

func BenchmarkDateFromFields(b *testing.B) {
	for b.Loop() {
		_, _ = dateFromFields(2026, 12, 15, clockTime{hour: 12}, time.UTC)
	}
}

func TestStrictAtoiAndAbs64(t *testing.T) {
	if n, err := strictAtoi("07", 1, 2); err != nil || n != 7 {
		t.Error("07")
	}
	for _, s := range []string{"", "123", "-1", "1a"} {
		if _, err := strictAtoi(s, 1, 2); err == nil {
			t.Errorf("%q accepted", s)
		}
	}
	if abs64(-5) != 5 || abs64(5) != 5 || abs64(math.MinInt64) != math.MaxInt64 {
		t.Error("abs64")
	}
}

func BenchmarkStrictAtoi(b *testing.B) {
	for b.Loop() {
		_, _ = strictAtoi("59", 2, 2)
	}
}

func BenchmarkAbs64(b *testing.B) {
	for b.Loop() {
		abs64(-12345)
	}
}
