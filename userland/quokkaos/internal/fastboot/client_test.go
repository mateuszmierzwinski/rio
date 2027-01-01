package fastboot

import (
	"errors"
	"strings"
	"testing"
)

// fakeLoader answers commands as a boot loader does.
type fakeLoader struct {
	sent  []string
	out   [][]byte
	flood bool
}

func (f *fakeLoader) Send(b []byte) error {
	command := string(b)
	f.sent = append(f.sent, command)
	switch {
	case command == "getvar:product":
		f.out = append(f.out, []byte("OKAYwalleye"))
	case command == "getvar:all":
		f.out = append(f.out, []byte("INFOproduct: walleye"), []byte("INFOsecure: yes"), []byte("OKAY"))
	case command == "download:00001000":
		f.out = append(f.out, []byte("DATA00001000"))
	case strings.HasPrefix(command, "getvar:"):
		f.out = append(f.out, []byte("FAILunknown variable"))
	default:
		f.out = append(f.out, []byte("OKAY"))
	}
	return nil
}

func (f *fakeLoader) Take(int) ([]byte, error) {
	if f.flood {
		return []byte("INFOagain"), nil
	}
	if len(f.out) == 0 {
		return nil, errors.New("nothing waits")
	}
	b := f.out[0]
	f.out = f.out[1:]
	return b, nil
}

func TestVariablesAndCommands(t *testing.T) {
	loader := &fakeLoader{}
	c := NewClient(loader)
	if v, err := c.Getvar("product"); err != nil || v != "walleye" {
		t.Fatalf("product: %q, %v", v, err)
	}
	if _, infos, err := c.Command("getvar:all"); err != nil || len(infos) != 2 || infos[1] != "secure: yes" {
		t.Fatalf("all: %v, %v", infos, err)
	}
	var refused *FailError
	if _, err := c.Getvar("nothing"); !errors.As(err, &refused) || refused.Reason != "unknown variable" {
		t.Fatalf("an unknown variable: %v", err)
	}
	if _, _, err := c.Command("reboot"); err != nil || loader.sent[len(loader.sent)-1] != "reboot" {
		t.Fatalf("reboot: %v", err)
	}
}

func TestCVEWhatADeviceMayNotDo(t *testing.T) {
	c := NewClient(&fakeLoader{})
	if _, _, err := c.Command(strings.Repeat("x", 65)); !errors.Is(err, ErrTooLong) {
		t.Fatalf("a long command: %v", err)
	}
	if _, _, err := c.Command(""); !errors.Is(err, ErrTooLong) {
		t.Fatalf("no command: %v", err)
	}
	if _, _, err := c.Command("download:00001000"); !errors.Is(err, ErrWantsData) {
		t.Fatalf("a download: %v", err)
	}
	if _, _, err := NewClient(&fakeLoader{flood: true}).Command("getvar:all"); !errors.Is(err, ErrTooMany) {
		t.Fatalf("lines without end: %v", err)
	}
	for _, b := range [][]byte{nil, []byte("OK"), []byte("WHAT is this")} {
		if _, _, err := splitAnswer(b); !errors.Is(err, ErrAnswer) {
			t.Errorf("%q taken as an answer", b)
		}
	}
	if _, text, _ := splitAnswer([]byte("OKAYa\x1b[2Jb\x00")); text != "a?[2Jb?" {
		t.Errorf("control bytes kept: %q", text)
	}
}

func BenchmarkSplitAnswer(b *testing.B) {
	raw := []byte("INFOproduct: walleye")
	for b.Loop() {
		_, _, _ = splitAnswer(raw)
	}
}
