package strftime

import (
	"testing"
	"time"
)

// sampleDate is a Saturday morning; samplePM the same day's evening, with
// nanoseconds. The expected strings are GNU date's in the C locale.
var (
	sampleDate = time.Date(2026, 12, 5, 7, 8, 9, 0, time.UTC)
	samplePM   = time.Date(2026, 12, 5, 19, 8, 9, 123456789, time.UTC)
)

func TestFormatConversions(t *testing.T) {
	cases := map[string]string{
		"%Y-%m-%d %H:%M:%S": "2026-12-05 07:08:09",
		"%a %b %e %Z":       "Sat Dec  5 UTC",
		"%F %T":             "2026-12-05 07:08:09",
		"%s":                "1796454489",
		"100%% %n%t":        "100% \n\t",
		"%j %I%p %R":        "339 07AM 07:08",
		"%U|%W|%V|%G|%g|%C": "48|48|49|2026|26|20",
		"%u|%w|%k|%l|%D|%h": "6|6| 7| 7|12/05/26|Dec",
		"%z|%:z|%::z|%:::z": "+0000|+00:00|+00:00:00|+00",
		"%-d|%_m|%Ey|%Oe":   "5|12|26| 5",
		"%010Y|%_5d|%-e":    "0000002026|    5|5",
	}
	for format, want := range cases {
		if got := Format(sampleDate, format); got != want {
			t.Errorf("Format(%q) = %q, want %q", format, got, want)
		}
	}
}

func TestFormatTextFlagsAndComposites(t *testing.T) {
	cases := map[string]string{
		"%P|%r|%c|%x":          "pm|07:08:09 PM|Sat Dec  5 19:08:09 2026|12/05/26",
		"%^a|%#Z|%#p|%10A|%^B": "SAT|utc|pm|  Saturday|DECEMBER",
		"%N|%3N|%X":            "123456789|123|19:08:09",
		"%#a":                  "SAT",
		"%k|%l|%I|%H":          "19| 7|07|19",
	}
	for format, want := range cases {
		if got := Format(samplePM, format); got != want {
			t.Errorf("Format(%q) = %q, want %q", format, got, want)
		}
	}
}

func TestFormatZoneOffsets(t *testing.T) {
	kolkata := sampleDate.In(time.FixedZone("IST", 5*3600+1800))
	if got := Format(kolkata, "%z|%:z|%::z|%:::z|%Z"); got != "+0530|+05:30|+05:30:00|+05:30|IST" {
		t.Errorf("Kolkata: %q", got)
	}
	west := sampleDate.In(time.FixedZone("", -(3*3600 + 30*60 + 15)))
	if got := Format(west, "%z|%:::z"); got != "-0330|-03:30:15" {
		t.Errorf("west: %q", got)
	}
}

func TestFormatKeepsWhatItDoesNotKnow(t *testing.T) {
	for format, want := range map[string]string{"%Q": "%Q", "50%": "50%", "": "", "plain": "plain", "%-": "%-", "%:d": "%:d"} {
		if got := Format(sampleDate, format); got != want {
			t.Errorf("Format(%q) = %q, want %q", format, got, want)
		}
	}
}

func TestFormatClampsHostileWidths(t *testing.T) {
	if got := Format(sampleDate, "%999999999999Y"); len(got) > maxWidth {
		t.Errorf("width not clamped: %d bytes", len(got))
	}
}

func TestParseSpec(t *testing.T) {
	sp, n := parseSpec("%-_^#12::Ez")
	if n != 11 || sp.pad != '_' || !sp.upper || !sp.swap || sp.width != 12 || sp.colons != 2 || sp.verb != 'z' {
		t.Errorf("parseSpec = %+v %d", sp, n)
	}
	if _, n := parseSpec("%_5"); n != 4 {
		t.Errorf("a cut-short spec's length is past its end: %d", n)
	}
}

func BenchmarkFormat(b *testing.B) {
	for b.Loop() {
		Format(sampleDate, "%a %b %e %H:%M:%S %Z %Y")
	}
}

func BenchmarkParseSpec(b *testing.B) {
	for b.Loop() {
		parseSpec("%_10:z")
	}
}
