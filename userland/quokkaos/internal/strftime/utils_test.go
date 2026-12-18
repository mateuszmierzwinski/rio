package strftime

import (
	"testing"
	"time"
)

func TestPad(t *testing.T) {
	cases := []struct {
		s     string
		width int
		fill  byte
		want  string
	}{
		{"5", 2, '0', "05"}, {"5", 3, ' ', "  5"}, {"-5", 4, '0', "-005"}, {"123", 2, '0', "123"}, {"", 0, '0', ""},
	}
	for _, c := range cases {
		if got := pad(c.s, c.width, c.fill); got != c.want {
			t.Errorf("pad(%q, %d, %q) = %q, want %q", c.s, c.width, c.fill, got, c.want)
		}
	}
}

func BenchmarkPad(b *testing.B) {
	for b.Loop() {
		pad("7", 2, '0')
	}
}

func TestPadCharAndFieldWidth(t *testing.T) {
	if padChar(spec{pad: '_'}, '0') != ' ' || padChar(spec{pad: '0'}, ' ') != '0' || padChar(spec{}, 'x') != 'x' {
		t.Error("padChar")
	}
	if fieldWidth(spec{pad: '-', width: 9}, 2) != 0 || fieldWidth(spec{width: 9}, 2) != 9 || fieldWidth(spec{}, 2) != 2 {
		t.Error("fieldWidth")
	}
}

func BenchmarkPadChar(b *testing.B) {
	for b.Loop() {
		padChar(spec{pad: '_'}, '0')
	}
}

func BenchmarkFieldWidth(b *testing.B) {
	for b.Loop() {
		fieldWidth(spec{width: 4}, 2)
	}
}

func TestApplyCase(t *testing.T) {
	if applyCase("Sat", spec{upper: true}) != "SAT" || applyCase("PM", spec{swap: true}) != "pm" ||
		applyCase("Sat", spec{swap: true}) != "SAT" || applyCase("Sat", spec{}) != "Sat" {
		t.Error("applyCase")
	}
}

func BenchmarkApplyCase(b *testing.B) {
	for b.Loop() {
		applyCase("Saturday", spec{upper: true})
	}
}

func TestZoneOffset(t *testing.T) {
	cases := map[[2]int]string{
		{0, 0}: "+0000", {19800, 1}: "+05:30", {-3600, 2}: "-01:00:00", {-3600, 3}: "-01",
		{19800, 3}: "+05:30", {-12615, 3}: "-03:30:15",
	}
	for in, want := range cases {
		if got := zoneOffset(in[0], in[1]); got != want {
			t.Errorf("zoneOffset(%d, %d) = %q, want %q", in[0], in[1], got, want)
		}
	}
}

func BenchmarkZoneOffset(b *testing.B) {
	for b.Loop() {
		zoneOffset(19800, 1)
	}
}

func TestClockAndWeekHelpers(t *testing.T) {
	midnight := time.Date(2026, 1, 4, 0, 0, 0, 0, time.UTC) // a Sunday
	noon := midnight.Add(12 * time.Hour)
	if hour12(midnight) != 12 || hour12(noon) != 12 || hour12(noon.Add(time.Hour)) != 1 {
		t.Error("hour12")
	}
	if isoWeekday(midnight) != 7 || isoWeekday(midnight.AddDate(0, 0, 1)) != 1 {
		t.Error("isoWeekday")
	}
	if weekFromSunday(midnight) != 1 || weekFromSunday(midnight.AddDate(0, 0, -1)) != 0 {
		t.Error("weekFromSunday")
	}
	if weekFromMonday(midnight) != 0 || weekFromMonday(midnight.AddDate(0, 0, 1)) != 1 {
		t.Error("weekFromMonday")
	}
	if isoWeek(time.Date(2027, 1, 1, 0, 0, 0, 0, time.UTC)) != 53 || isoYear(time.Date(2027, 1, 1, 0, 0, 0, 0, time.UTC)) != 2026 {
		t.Error("ISO week of 2027-01-01 is 2026's 53rd")
	}
}

func BenchmarkHour12(b *testing.B) {
	for b.Loop() {
		hour12(sampleDate)
	}
}

func BenchmarkIsoWeekday(b *testing.B) {
	for b.Loop() {
		isoWeekday(sampleDate)
	}
}

func BenchmarkWeekFromSunday(b *testing.B) {
	for b.Loop() {
		weekFromSunday(sampleDate)
	}
}

func BenchmarkWeekFromMonday(b *testing.B) {
	for b.Loop() {
		weekFromMonday(sampleDate)
	}
}

func BenchmarkIsoWeek(b *testing.B) {
	for b.Loop() {
		isoWeek(sampleDate)
	}
}

func BenchmarkIsoYear(b *testing.B) {
	for b.Loop() {
		isoYear(sampleDate)
	}
}

func TestFloorDivAndMod(t *testing.T) {
	if floorDiv(2026, 100) != 20 || floorDiv(-1, 100) != -1 || floorDiv(-100, 100) != -1 {
		t.Error("floorDiv")
	}
	if floorMod(2026, 100) != 26 || floorMod(-1, 100) != 99 {
		t.Error("floorMod")
	}
}

func BenchmarkFloorDiv(b *testing.B) {
	for b.Loop() {
		floorDiv(-2026, 100)
	}
}

func BenchmarkFloorMod(b *testing.B) {
	for b.Loop() {
		floorMod(-2026, 100)
	}
}
