package ftp

import (
	"net"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

var (
	testNow  = time.Date(2026, 11, 3, 12, 0, 0, 0, time.UTC)
	testFile = entry{info: fsys.Info{Name: "a.txt", Size: 1234, ModTime: time.Date(2026, 10, 1, 8, 5, 0, 0, time.UTC)}, perm: fsys.PermWrite}
	testDir  = entry{info: fsys.Info{Name: "photos", Dir: true, ModTime: time.Date(2020, 1, 2, 3, 4, 5, 0, time.UTC)}, perm: fsys.PermRead}
)

func TestFormatReply(t *testing.T) {
	if got := formatReply(200, "ok"); got != "200 ok\r\n" {
		t.Errorf("formatReply = %q", got)
	}
	if got := formatReply(550, "x\r\n250 fake"); strings.Count(got, "\r\n") != 1 {
		t.Errorf("reply text broke the line: %q", got)
	}
}

func TestFormatMultiline(t *testing.T) {
	got := formatMultiline(211, "Features:", []string{"SIZE", "211 fake end"}, "End")
	want := "211-Features:\r\n SIZE\r\n 211 fake end\r\n211 End\r\n"
	if got != want {
		t.Errorf("formatMultiline = %q", got)
	}
}

func TestFormatPassiveReplies(t *testing.T) {
	if got := formatPASV(net.IPv4(192, 168, 1, 2), 50001); got != "Entering Passive Mode (192,168,1,2,195,81)." {
		t.Errorf("formatPASV = %q", got)
	}
	if got := formatEPSV(50001); got != "Entering Extended Passive Mode (|||50001|)" {
		t.Errorf("formatEPSV = %q", got)
	}
}

func TestModeString(t *testing.T) {
	cases := map[string]entry{
		"drwxr-xr-x": {info: fsys.Info{Dir: true}, perm: fsys.PermWrite},
		"dr-xr-xr-x": {info: fsys.Info{Dir: true}, perm: fsys.PermRead},
		"-rw-r--r--": {perm: fsys.PermWrite},
		"-r--r--r--": {perm: fsys.PermRead},
	}
	for want, e := range cases {
		if got := modeString(e); got != want {
			t.Errorf("modeString = %q; want %q", got, want)
		}
	}
}

func TestFormatListLine(t *testing.T) {
	if got := formatListLine(testFile, testNow); got != "-rw-r--r-- 1 fssd fssd          1234 Oct  1 08:05 a.txt\r\n" {
		t.Errorf("recent line = %q", got)
	}
	if got := formatListLine(testDir, testNow); got != "dr-xr-xr-x 1 fssd fssd             0 Jan  2  2020 photos\r\n" {
		t.Errorf("old line = %q", got)
	}
	evil := entry{info: fsys.Info{Name: "x\r\n-rw 1 a b 0 Jan 1 00:00 y"}}
	if got := formatListLine(evil, testNow); strings.Count(got, "\r\n") != 1 {
		t.Errorf("name broke the listing: %q", got)
	}
}

func TestListBodies(t *testing.T) {
	entries := []entry{testDir, testFile}
	if got := string(formatNames(entries)); got != "photos\r\na.txt\r\n" {
		t.Errorf("formatNames = %q", got)
	}
	if got := string(formatList(entries, testNow)); strings.Count(got, "\r\n") != 2 {
		t.Errorf("formatList = %q", got)
	}
	if got := listLines(entries, testNow); len(got) != 2 || strings.Contains(got[1], "\r\n") {
		t.Errorf("listLines = %q", got)
	}
	if len(listLines(nil, testNow)) != 0 {
		t.Error("listLines of nothing")
	}
}

func TestPermFacts(t *testing.T) {
	cases := map[string]entry{
		"celmp":   {info: fsys.Info{Dir: true}, perm: fsys.PermWrite, fixed: true},
		"cdeflmp": {info: fsys.Info{Dir: true}, perm: fsys.PermWrite},
		"el":      {info: fsys.Info{Dir: true}, perm: fsys.PermRead},
		"adfrw":   {perm: fsys.PermWrite},
		"r":       {perm: fsys.PermRead},
	}
	for want, e := range cases {
		if got := permFacts(e); got != want {
			t.Errorf("permFacts = %q; want %q", got, want)
		}
	}
}

func TestFormatFactsAndMLSD(t *testing.T) {
	if got := formatFacts(testFile); got != "type=file;size=1234;modify=20261001080500;perm=adfrw;" {
		t.Errorf("file facts = %q", got)
	}
	if got := formatFacts(entry{info: fsys.Info{Dir: true}, perm: fsys.PermRead, fixed: true}); got != "type=dir;perm=el;" {
		t.Errorf("root facts = %q", got)
	}
	got := string(formatMLSD([]entry{testDir}))
	if got != "type=dir;modify=20200102030405;perm=el; photos\r\n" {
		t.Errorf("formatMLSD = %q", got)
	}
}

func TestFormatMDTM(t *testing.T) {
	loc := time.FixedZone("x", 3600)
	if got := formatMDTM(time.Date(2026, 1, 1, 1, 0, 0, 0, loc)); got != "20260101000000" {
		t.Errorf("formatMDTM = %q (must be UTC)", got)
	}
}

func BenchmarkFormatReply(b *testing.B) {
	for b.Loop() {
		_ = formatReply(226, msgComplete)
	}
}

func BenchmarkFormatListLine(b *testing.B) {
	for b.Loop() {
		_ = formatListLine(testFile, testNow)
	}
}

func BenchmarkFormatFacts(b *testing.B) {
	for b.Loop() {
		_ = formatFacts(testFile)
	}
}

func BenchmarkFormatMLSD(b *testing.B) {
	entries := []entry{testDir, testFile, testFile, testFile}
	for b.Loop() {
		_ = formatMLSD(entries)
	}
}
