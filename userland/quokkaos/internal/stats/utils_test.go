package stats

import (
	"testing"
	"time"
)

func TestParseThermalConvertsMillidegreesToOneDecimal(t *testing.T) {
	cases := map[string]float64{
		"temp_millidegrees: 41708\n":                                  41.7,
		"temp_millidegrees: 41592":                                    41.6,
		"temp_millidegrees: 38299\ntemp_celsius: 38.299\nraw: 2059\n": 38.3,
		"sensor: x\n  temp_millidegrees:   40050  \n":                 40.1,
		"temp_millidegrees: -1250\n":                                  -1.3,
		"temp_millidegrees: 0\n":                                      0,
	}
	for text, want := range cases {
		got, ok := parseThermal(text)
		if !ok || got != want {
			t.Errorf("parseThermal(%q) = %v, %v; want %v", text, got, ok, want)
		}
	}
}

func TestParseThermalRefusesWhatIsNotAReading(t *testing.T) {
	for _, text := range []string{
		"",
		"temp_millidegrees: unreadable\nraw: 0\n",
		"temp_millidegrees:\n",
		"temp_millidegrees: 41.7\n",
		"temp_celsius: 41.7\n",
		"41708\n",
	} {
		if got, ok := parseThermal(text); ok {
			t.Errorf("parseThermal(%q) = %v, want no reading", text, got)
		}
	}
}

func BenchmarkParseThermal(b *testing.B) {
	for b.Loop() {
		_, _ = parseThermal("temp_millidegrees: 41708\ntemp_celsius: 41.708\n")
	}
}

func TestParseLoadReadsTheKernelLine(t *testing.T) {
	l, ok := ParseLoad("0.15 1.05 2.50 3/82 345\n")
	if !ok || l.One != 0.15 || l.Five != 1.05 || l.Fifteen != 2.5 || l.Running != 3 || l.Total != 82 {
		t.Fatalf("ParseLoad = %+v, %v", l, ok)
	}
}

func TestParseLoadRefusesWhatIsNotALoadLine(t *testing.T) {
	for _, line := range []string{"", "0.1 0.2 0.3", "a 0.2 0.3 1/2 3", "0.1 0.2 0.3 12 3", "0.1 0.2 0.3 x/2 3"} {
		if _, ok := ParseLoad(line); ok {
			t.Errorf("ParseLoad(%q) accepted", line)
		}
	}
}

func TestParseUptimeTakesTheFirstField(t *testing.T) {
	if got := ParseUptime("6831.59 0.00"); got != 6831.59 {
		t.Fatalf("ParseUptime = %v", got)
	}
	if got := ParseUptime(""); got != 0 {
		t.Fatalf("ParseUptime(\"\") = %v", got)
	}
}

func TestFormatUptimeMatchesProcps(t *testing.T) {
	cases := map[float64]string{
		0:                       "0 min",
		59:                      "0 min",
		5 * 60:                  "5 min",
		2*3600 + 7*60:           " 2:07",
		86400 + 12*60:           "1 day, 12 min",
		3*86400 + 2*3600 + 7*60: "3 days,  2:07",
		11*3600 + 5*60:          "11:05",
	}
	for seconds, want := range cases {
		if got := FormatUptime(seconds); got != want {
			t.Errorf("FormatUptime(%v) = %q, want %q", seconds, got, want)
		}
	}
}

func TestUptimeLine(t *testing.T) {
	now := time.Date(2026, 12, 15, 14, 3, 12, 0, time.UTC)
	got := UptimeLine(now, 6900, Load{One: 0.5, Five: 0.25, Fifteen: 0.125})
	want := " 14:03:12 up  1:55,  load average: 0.50, 0.25, 0.12"
	if got != want {
		t.Fatalf("UptimeLine = %q, want %q", got, want)
	}
}

func BenchmarkParseLoad(b *testing.B) {
	for b.Loop() {
		ParseLoad("0.15 1.05 2.50 3/82 345")
	}
}

func BenchmarkFormatUptime(b *testing.B) {
	for b.Loop() {
		FormatUptime(3*86400 + 2*3600 + 7*60)
	}
}

func BenchmarkUptimeLine(b *testing.B) {
	now := time.Now()
	for b.Loop() {
		UptimeLine(now, 6900, Load{})
	}
}
