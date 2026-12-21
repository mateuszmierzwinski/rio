// SPDX-License-Identifier: MIT

package review

import (
	"errors"
	"reflect"
	"strings"
	"testing"
	"time"
)

var sample = Entry{time.Date(2026, 12, 19, 18, 30, 5, 0, time.UTC), "K2.1", EventChanges, "docs/a, b.md", SHA([]byte("x")), "matt",
	"first line\nsecond, with \"quotes\" | and a bar"}

func TestLogRoundTrip(t *testing.T) {
	line, err := FormatEntry(sample)
	if err != nil {
		t.Fatal(err)
	}
	got, err := ParseLog([]byte(strings.Join(LogHeader, ",") + "\n" + string(line) + string(line)))
	if err != nil || len(got) != 2 || !reflect.DeepEqual(got[1], sample) {
		t.Errorf("got %+v, %v", got, err)
	}
}

func TestParseLogEmpty(t *testing.T) {
	for _, s := range []string{"", "\n"} {
		if got, err := ParseLog([]byte(s)); err != nil || len(got) != 0 {
			t.Errorf("%q = %v, %v", s, got, err)
		}
	}
}

func TestParseLogRefusesDamage(t *testing.T) {
	head := strings.Join(LogHeader, ",") + "\n"
	for _, s := range []string{
		"time,row\n", "a,b,c,d,e,f,g\n", head + "yesterday,K2.1,approve,,x,matt,\n",
		head + "2026-12-19T12:00:00Z,K2.1,aprove,,x,matt,\n", head + "2026-12-19T12:00:00Z,K2.1\n", head + "\"open",
	} {
		if _, err := ParseLog([]byte(s)); !errors.Is(err, ErrBadLog) {
			t.Errorf("%q: %v", s, err)
		}
	}
}

func TestCleanText(t *testing.T) {
	if got, err := CleanText("  a\r\nb\x1b[2J\x00\tc \xff "); err != nil || got != "a\nb[2Jc ?" {
		t.Errorf("%q, %v", got, err)
	}
	if _, err := CleanText(strings.Repeat("a", maxText+1)); !errors.Is(err, ErrTooLong) {
		t.Errorf("err = %v", err)
	}
}

func TestOneLine(t *testing.T) {
	if got := OneLine("a\n b | c  d"); got != "a b / c d" {
		t.Errorf("%q", got)
	}
	if got := OneLine(""); got != "" {
		t.Errorf("%q", got)
	}
}

func TestShort(t *testing.T) {
	if Short("0123456789") != "01234567" || Short("01") != "01" {
		t.Error("Short")
	}
}

func BenchmarkParseLog(b *testing.B) {
	line, _ := FormatEntry(sample)
	data := []byte(strings.Join(LogHeader, ",") + "\n" + strings.Repeat(string(line), 200))
	for b.Loop() {
		_, _ = ParseLog(data)
	}
}

func BenchmarkFormatEntry(b *testing.B) {
	for b.Loop() {
		_, _ = FormatEntry(sample)
	}
}

func BenchmarkCleanText(b *testing.B) {
	for b.Loop() {
		_, _ = CleanText(sample.Text)
	}
}

func BenchmarkOneLine(b *testing.B) {
	for b.Loop() {
		OneLine(sample.Text)
	}
}

func BenchmarkSHA(b *testing.B) {
	for b.Loop() {
		SHA([]byte(sample.Text))
	}
}

func BenchmarkShort(b *testing.B) {
	for b.Loop() {
		Short(sample.SHA)
	}
}

func TestOpensItem(t *testing.T) {
	for _, e := range []Event{EventRequest, EventAtBoard} {
		if !opensItem(e) {
			t.Errorf("%s does not open an item", e)
		}
	}
	for _, e := range []Event{EventAttach, EventApprove, EventChanges, EventComment, "bogus", ""} {
		if opensItem(e) {
			t.Errorf("%q opens an item", e)
		}
	}
}

func TestAtBoardRoundTrips(t *testing.T) {
	e := sample
	e.Event = EventAtBoard
	line, err := FormatEntry(e)
	if err != nil {
		t.Fatal(err)
	}
	got, err := ParseLog([]byte(strings.Join(LogHeader, ",") + "\n" + string(line)))
	if err != nil || len(got) != 1 || got[0].Event != EventAtBoard {
		t.Errorf("got %+v, %v", got, err)
	}
}

func BenchmarkOpensItem(b *testing.B) {
	for b.Loop() {
		opensItem(EventAtBoard)
	}
}
