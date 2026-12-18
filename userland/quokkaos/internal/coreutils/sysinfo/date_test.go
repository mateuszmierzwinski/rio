package sysinfo

import (
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// The bench's clock is Tuesday 2026-12-15 12:00:00 UTC.

func TestDateFormats(t *testing.T) {
	b := coretest.NewBench()
	cases := map[string][]string{
		"Tue Dec 15 12:00:00 UTC 2026\n":        nil,
		"2026-12-15 12:00\n":                    {"+%F %R"},
		"Tue, 15 Dec 2026 12:00:00 +0000\n":     {"-R"},
		"2026-12-15\n":                          {"-I"},
		"2026-12-15T12:00:00+00:00\n":           {"-Iseconds"},
		"2026-12-15T12+00:00\n":                 {"-Ih"},
		"2026-12-15T12:00+00:00\n":              {"--iso-8601=minutes"},
		"2026-12-15T12:00:00,000000000+00:00\n": {"-Ins"},
		"2026-12-15 12:00:00+00:00\n":           {"--rfc-3339=seconds"},
		"2026-12-15 12:00:00.000000000+00:00\n": {"--rfc-3339=ns"},
	}
	for want, args := range cases {
		r := b.Run(dateTool{}, "", args...)
		if r.Out != want || r.Status != 0 {
			t.Errorf("date %q = %q (%q) %d, want %q", args, r.Out, r.Err, r.Status, want)
		}
	}
}

func TestDateUTCConvertsTheZone(t *testing.T) {
	b := coretest.NewBench()
	b.Sys.Clock = time.Date(2026, 12, 15, 12, 0, 0, 0, time.FixedZone("CET", 3600))
	expect(t, b.Run(dateTool{}, "", "+%H %Z"), "12 CET\n", "", 0)
	expect(t, b.Run(dateTool{}, "", "-u", "+%H %Z"), "11 UTC\n", "", 0)
}

func TestDateDescribedByD(t *testing.T) {
	b := coretest.NewBench()
	cases := map[string]string{
		"@0":                  "1970-01-01 00:00:00",
		"@1767323045.5":       "2026-01-02 03:04:05",
		"2026-01-02 03:04:05": "2026-01-02 03:04:05",
		"2026-01-02":          "2026-01-02 00:00:00",
		"2026-01-02T03:04Z":   "2026-01-02 03:04:00",
		"now":                 "2026-12-15 12:00:00",
		"today":               "2026-12-15 12:00:00",
		"yesterday":           "2026-12-14 12:00:00",
		"tomorrow":            "2026-12-16 12:00:00",
		"3 days ago":          "2026-12-12 12:00:00",
		"2 hours ago":         "2026-12-15 10:00:00",
		"next month":          "2027-01-15 12:00:00",
		"2026-12-15 +1 week":  "2026-12-22 00:00:00",
		"09:30":               "2026-12-15 09:30:00",
		"":                    "2026-12-15 00:00:00",
	}
	for in, want := range cases {
		r := b.Run(dateTool{}, "", "-d", in, "+%F %T")
		if r.Out != want+"\n" || r.Status != 0 {
			t.Errorf("date -d %q = %q (%q), want %q", in, r.Out, r.Err, want)
		}
	}
}

func TestDateReference(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "x", 0o644)
	if err := b.FS.Chtimes("/f", time.Unix(0, 0), time.Date(2020, 2, 29, 1, 2, 3, 0, time.UTC)); err != nil {
		t.Fatal(err)
	}
	expect(t, b.Run(dateTool{}, "", "-r", "/f", "+%F %T"), "2020-02-29 01:02:03\n", "", 0)
	expect(t, b.Run(dateTool{}, "", "-r", "/nope"), "", "date: /nope: No such file or directory\n", 1)
}

func TestDateSets(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(dateTool{}, "", "-s", "2026-01-01 08:00", "+%F %T"), "2026-01-01 08:00:00\n", "", 0)
	if !b.Sys.SetAt.Equal(time.Date(2026, 1, 1, 8, 0, 0, 0, time.UTC)) {
		t.Errorf("set to %v", b.Sys.SetAt)
	}
	expect(t, b.Run(dateTool{}, "", "010203042027.05", "+%F %T"), "2027-01-02 03:04:05\n", "", 0)
	expect(t, b.Run(dateTool{}, "", "12312359"), "Fri Dec 31 23:59:00 UTC 2027\n", "", 0)
	b.Sys.Err = errPermissionFixture
	expect(t, b.Run(dateTool{}, "", "-s", "now"), "", "date: cannot set date: Operation not permitted\n", 1)
}

func TestDateErrors(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(dateTool{}, "", "-d", "garbage"), "", "date: invalid date 'garbage'\n", 1)
	expect(t, b.Run(dateTool{}, "", "-R", "+%F"), "", "*", 1)
	expect(t, b.Run(dateTool{}, "", "-d", "now", "-r", "/f"), "", "*", 1)
	expect(t, b.Run(dateTool{}, "", "-d", "now", "0101"), "", "*", 1)
	expect(t, b.Run(dateTool{}, "", "-Ibogus"), "", "*", 1)
	expect(t, b.Run(dateTool{}, "", "+%F", "+%T"), "", "*", 2)
	expect(t, b.Run(dateTool{}, "", "13312359"), "", "date: invalid date '13312359'\n", 1)
	expect(t, b.Run(dateTool{}, "", "-Q"), "", "*", 2)
}
