package debugger

import (
	"errors"
	"reflect"
	"strings"
	"testing"
)

func TestParseRecord(t *testing.T) {
	for line, want := range map[string]Record{
		`hart=4`:                              {Fields: []Field{{"hart", "4"}}},
		`bt n=0 pc=0x1 at=xfs_read+0x1c`:      {Name: "bt", Fields: []Field{{"n", "0"}, {"pc", "0x1"}, {"at", "xfs_read+0x1c"}}},
		`thread tid=1 name="a b" state=ready`: {Name: "thread", Fields: []Field{{"tid", "1"}, {"name", "a b"}, {"state", "ready"}}},
		`irq name="" taken=0`:                 {Name: "irq", Fields: []Field{{"name", ""}, {"taken", "0"}}},
		`log text=a "quoted" b=c`:             {Name: "log", Fields: []Field{{"text", `a "quoted" b=c`}}},
		`log text=`:                           {Name: "log", Fields: []Field{{"text", ""}}},
	} {
		want.Line = line
		if got, err := ParseRecord(line); err != nil || !reflect.DeepEqual(got, want) {
			t.Errorf("%q = %+v, %v", line, got, err)
		}
	}
}

func TestParseRecordRefuses(t *testing.T) {
	for _, line := range []string{
		"", "thread", "thread tid", "thread tid=", "thread tid=1 nam", `thread name="open`,
		`thread name="a"b=1`, "Thread tid=1", "thread tid=1  x=2", "=1", `a=x"y`, "kdl> ",
	} {
		if r, err := ParseRecord(line); !errors.Is(err, ErrNotRecord) {
			t.Errorf("%q = %+v, %v", line, r, err)
		}
	}
}

func TestRecordGet(t *testing.T) {
	r := Record{Fields: []Field{{"a", "1"}, {"a", "2"}}}
	if v, ok := r.Get("a"); !ok || v != "1" {
		t.Errorf("a = %q, %v", v, ok)
	}
	if _, ok := r.Get("b"); ok {
		t.Error("b was found")
	}
}

func TestValidCommand(t *testing.T) {
	for command, want := range map[string]bool{
		"bt": true, "mem 0x80200000 32": true, strings.Repeat("a", 126): true,
		"": false, " bt": false, "bt ": false, "bt\r": false, "b\x1dt": false, "żółw": false, strings.Repeat("a", 127): false,
	} {
		if got := ValidCommand(command); got != want {
			t.Errorf("ValidCommand(%.20q) = %v", command, got)
		}
	}
}

func TestPrintable(t *testing.T) {
	if got := Printable("a\tb \x1b[2Jc\x07\x9b\xff~"); got != "a\tb ?[2Jc???~" {
		t.Errorf("got %q", got)
	}
}

func TestParseRC(t *testing.T) {
	if rc, err := parseRC("-22"); err != nil || rc != -22 {
		t.Errorf("-22 = %d, %v", rc, err)
	}
	for _, s := range []string{"", "x", "1 2", "99999999999"} {
		if _, err := parseRC(s); !errors.Is(err, ErrTrailer) {
			t.Errorf("%q: %v", s, err)
		}
	}
}

func TestParseLines(t *testing.T) {
	if r, err := parseLines("\na=1\n\nb=2\n"); err != nil || len(r) != 2 {
		t.Errorf("%+v, %v", r, err)
	}
	if _, err := parseLines("a=1\nbroken\n"); !errors.Is(err, ErrNotRecord) {
		t.Errorf("err = %v", err)
	}
}

func TestClean(t *testing.T) {
	if got := clean([]byte("a\r\n\x00b")); got != "a\nb" {
		t.Errorf("got %q", got)
	}
	if got := clean(nil); got != "" {
		t.Errorf("nothing = %q", got)
	}
}

const sampleLine = `thread tid=45 pid=1 name="init" state=blocked hart=3 nice=0 cpu_ms=1 deadline_ms=-1 pc=0x7ccd4`

func BenchmarkParseRecord(b *testing.B) {
	for b.Loop() {
		_, _ = ParseRecord(sampleLine)
	}
}

func BenchmarkParseLines(b *testing.B) {
	text := strings.Repeat(sampleLine+"\n", 100)
	for b.Loop() {
		_, _ = parseLines(text)
	}
}

func BenchmarkPrintable(b *testing.B) {
	for b.Loop() {
		Printable(sampleLine)
	}
}

func BenchmarkValidCommand(b *testing.B) {
	for b.Loop() {
		ValidCommand("mem 0x80200000 32")
	}
}

func BenchmarkParseRC(b *testing.B) {
	for b.Loop() {
		_, _ = parseRC("0")
	}
}

func BenchmarkClean(b *testing.B) {
	p := []byte(strings.Repeat(sampleLine+"\r\n", 50))
	for b.Loop() {
		clean(p)
	}
}
