package areas

import (
	"crypto/sha256"
	"errors"
	"strings"
	"testing"
)

type fakeConfigs struct {
	lines []ConfLine
	err   error
}

func (f fakeConfigs) Lines() ([]ConfLine, error) { return f.lines, f.err }

type fakeHasher map[string][32]byte

func (f fakeHasher) Hash(path string) ([32]byte, error) {
	if sum, ok := f[path]; ok {
		return sum, nil
	}
	return [32]byte{}, errors.New("no such file")
}

type fakePolicy struct {
	written []string
	refuse  string
}

func (f *fakePolicy) Write(line string) error {
	if f.refuse != "" && strings.Contains(line, f.refuse) {
		return errors.New("invalid argument")
	}
	f.written = append(f.written, line)
	return nil
}

func lines(texts ...string) fakeConfigs {
	var c fakeConfigs
	for i, t := range texts {
		c.lines = append(c.lines, ConfLine{File: "core.conf", Number: i + 1, Text: t})
	}
	return c
}

func TestMembersAreMeasuredAsInstalled(t *testing.T) {
	sum := sha256.Sum256([]byte("soundd"))
	p := &fakePolicy{}
	r, err := NewLoader(lines("# the sound server", "", "area core.servers.audio.playback size=1M rw=/usr/sbin/soundd ro=/usr/bin/top!bypath"),
		fakeHasher{"/usr/sbin/soundd": sum}, p).Load()
	if err != nil || r.Loaded != 1 || len(r.Problems) != 0 {
		t.Fatalf("report %+v, %v", r, err)
	}
	want := "area core.servers.audio.playback size=1M rw=/usr/sbin/soundd@sha256:" + hexOf(sum) + " ro=/usr/bin/top"
	if len(p.written) != 1 || p.written[0] != want {
		t.Errorf("wrote %q", p.written)
	}
}

func TestAHashGivenIsKeptAndDropsPass(t *testing.T) {
	p := &fakePolicy{}
	r, _ := NewLoader(lines("area a size=4K rw=/x@sha256:00", "drop a"), fakeHasher{}, p).Load()
	if r.Loaded != 2 || p.written[0] != "area a size=4K rw=/x@sha256:00" || p.written[1] != "drop a" {
		t.Errorf("report %+v, wrote %q", r, p.written)
	}
}

// A bad line is reported with where it was, and the others still load.
func TestPortMembersAreMeasuredToo(t *testing.T) {
	sum := sha256.Sum256([]byte("/sbin/displayd"))
	p := &fakePolicy{}
	r, err := NewLoader(lines("port core.servers.display.wayland owner=/sbin/displayd send=/bin/x!bypath"), fakeHasher{"/sbin/displayd": sum}, p).Load()
	want := "port core.servers.display.wayland owner=/sbin/displayd@sha256:" + hexOf(sum) + " send=/bin/x"
	if err != nil || r.Loaded != 1 || p.written[0] != want {
		t.Fatalf("%+v %v %q", r, err, p.written)
	}
}

func TestABadLineDoesNotStopTheRest(t *testing.T) {
	p := &fakePolicy{refuse: "refused"}
	r, err := NewLoader(lines("area a size=4K rw=/missing", "rubbish here", "area b size=4K rw=relative",
		"area refused size=4K rw=/x!bypath", "area ok size=4K rw=/x!bypath"), fakeHasher{}, p).Load()
	if err != nil || r.Loaded != 1 || len(r.Problems) != 4 {
		t.Fatalf("report %+v, %v", r, err)
	}
	if r.Problems[1].Number != 2 || !errors.Is(r.Problems[1].Err, ErrEntry) || !errors.Is(r.Problems[2].Err, ErrMember) {
		t.Errorf("problems %+v", r.Problems)
	}
}

func TestAnUnreadableConfigurationIsAnError(t *testing.T) {
	if _, err := NewLoader(fakeConfigs{err: errors.New("no dir")}, fakeHasher{}, &fakePolicy{}).Load(); err == nil {
		t.Error("loaded from nothing")
	}
}

func hexOf(sum [32]byte) string {
	return withHash("", sum)[len(hashMark):]
}
