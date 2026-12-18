package runlevel

import (
	"errors"
	"os"
	"strings"
	"testing"
)

// fakeFiles is the filesystem the tests work against.
//
// A fake rather than a temporary directory because the symlink syscalls this
// package is built on are not implemented by the kernel yet: a real
// filesystem test would pass on this workstation and say nothing about the
// board. The fake states the contract instead.
type fakeFiles struct {
	dirs     map[string][]string
	links    map[string]string
	resolves map[string]bool
	contents map[string]string
}

func (f *fakeFiles) List(dir string) ([]string, error) {
	got, ok := f.dirs[dir]
	if !ok {
		return nil, os.ErrNotExist
	}
	return got, nil
}

func (f *fakeFiles) ReadLink(p string) (string, error) {
	got, ok := f.links[p]
	if !ok {
		return "", os.ErrInvalid
	}
	return got, nil
}

func (f *fakeFiles) Exists(p string) bool { return f.resolves[p] }

func (f *fakeFiles) ReadFile(p string) ([]byte, error) {
	got, ok := f.contents[p]
	if !ok {
		return nil, os.ErrNotExist
	}
	return []byte(got), nil
}

// The instance rule: OpenRC's, the instance after the first dot.
func TestNameRule(t *testing.T) {
	for _, c := range []struct {
		in, base, instance string
		ok                 bool
	}{
		{"net", "net", "", true},
		{"net.eth0", "net", "eth0", true},
		{"httpd", "httpd", "", true},
		{"net.toml", "", "", false}, // a leftover of the old format is not a service
		{".hidden", "", "", false},
		{"", "", "", false},
	} {
		got, ok := Default().Name(c.in)
		if ok != c.ok {
			t.Fatalf("Name(%q) ok = %v, want %v", c.in, ok, c.ok)
		}
		if ok && (got.Base != c.base || got.Instance != c.instance) {
			t.Fatalf("Name(%q) = %q/%q, want %q/%q", c.in, got.Base, got.Instance, c.base, c.instance)
		}
	}
}

// An instance's conf.d file is its own, not the base service's — the whole
// point of an instance being that its configuration differs.
func TestAnInstanceHasItsOwnConfd(t *testing.T) {
	r := Default()
	if got := r.ConfPath("net.eth0"); got != "/etc/conf.d/net.eth0" {
		t.Fatalf("ConfPath = %q", got)
	}
	if got := r.ConfPath("net"); got != "/etc/conf.d/net" {
		t.Fatalf("ConfPath = %q", got)
	}
}

// RC_INSTANCE is set for an instance and absent for a base service, so a
// program need not tell an empty value from an unset one.
func TestInstanceEnv(t *testing.T) {
	if got := InstanceEnv(Name{Base: "net", Instance: "eth0"}); got["RC_INSTANCE"] != "eth0" {
		t.Fatalf("instance env = %v", got)
	}
	if got := InstanceEnv(Name{Base: "net"}); got != nil {
		t.Fatalf("a base service got %v", got)
	}
}

// The mask marker lives apart from the runlevels: masking is the absence of
// configuration rather than a kind of it.
func TestTheMaskMarkerIsItsOwnDirectory(t *testing.T) {
	if got := Default().MaskPath("httpd"); got != "/etc/runlevels/masked/httpd" {
		t.Fatalf("MaskPath = %q", got)
	}
}

// A broken symlink is reported and skipped; the services beside it still
// start. That is the required behaviour and the reason this returns two
// values rather than an error.
func TestABrokenLinkIsSkippedAndTheRestSurvive(t *testing.T) {
	f := &fakeFiles{
		dirs:  map[string][]string{"/etc/runlevels/default": {"good", "gone"}},
		links: map[string]string{"/etc/runlevels/default/gone": "/etc/init.d/gone"},
		resolves: map[string]bool{
			"/etc/runlevels/default/good": true,
		},
	}
	names, broken := Enabled(f, Default(), "default")
	if len(names) != 1 || names[0] != "good" {
		t.Fatalf("names = %v, want just good", names)
	}
	if len(broken) != 1 {
		t.Fatalf("broken = %v, want one", broken)
	}
	var link *BrokenLinkError
	if !errors.As(broken[0], &link) || !strings.Contains(link.Error(), "/etc/init.d/gone") {
		t.Fatalf("broken[0] = %v, want it to name the target", broken[0])
	}
}

// An absent runlevel is empty rather than an error: a system with no
// sysinit services is ordinary, and refusing to boot over it would be absurd.
func TestAnAbsentRunlevelIsEmpty(t *testing.T) {
	names, broken := Enabled(&fakeFiles{}, Default(), "sysinit")
	if len(names) != 0 || len(broken) != 0 {
		t.Fatalf("names/broken = %v/%v", names, broken)
	}
}

// Likewise nothing masked.
func TestNothingMaskedIsNotAnError(t *testing.T) {
	if got := Masked(&fakeFiles{}, Default()); len(got) != 0 {
		t.Fatalf("masked = %v", got)
	}
}

func TestMaskedReadsTheDirectory(t *testing.T) {
	f := &fakeFiles{dirs: map[string][]string{"/etc/runlevels/masked": {"httpd", "ntpd"}}}
	got := Masked(f, Default())
	if !got["httpd"] || !got["ntpd"] || len(got) != 2 {
		t.Fatalf("masked = %v", got)
	}
}

// Discover finds instances as separate services, because that is what they
// are: separate configuration under a separate name.
func TestDiscoverTreatsAnInstanceAsItsOwnService(t *testing.T) {
	f := &fakeFiles{
		dirs: map[string][]string{"/etc/init.d": {"net", "net.eth0", "old.toml"}},
		resolves: map[string]bool{
			"/etc/init.d/net":      true,
			"/etc/init.d/net.eth0": true,
			"/etc/init.d/old.toml": true,
		},
	}
	got, broken := Discover(f, Default())
	if len(broken) != 0 {
		t.Fatalf("broken = %v", broken)
	}
	if len(got) != 2 || got["net"].Instance != "" || got["net.eth0"].Instance != "eth0" {
		t.Fatalf("discovered = %v", got)
	}
}

// The runlevel order is fixed, so a directory appearing under
// /etc/runlevels cannot insert itself into the boot sequence.
func TestTheRunlevelOrderIsFixed(t *testing.T) {
	if strings.Join(Order, ",") != "sysinit,boot,default,shutdown" {
		t.Fatalf("Order = %v", Order)
	}
}

func BenchmarkName(b *testing.B) {
	r := Default()
	for b.Loop() {
		_, _ = r.Name("net.eth0")
	}
}

func BenchmarkEnabled(b *testing.B) {
	f := &fakeFiles{
		dirs:     map[string][]string{"/etc/runlevels/default": {"a", "b", "c"}},
		resolves: map[string]bool{"/etc/runlevels/default/a": true, "/etc/runlevels/default/b": true, "/etc/runlevels/default/c": true},
	}
	r := Default()
	for b.Loop() {
		_, _ = Enabled(f, r, "default")
	}
}

func TestScriptNames(t *testing.T) {
	r := Default()
	n, ok := r.Name("net.eth0")
	if !ok || n.Base != "net" || n.Instance != "eth0" || r.ServicePath("net.eth0") != "/etc/init.d/net.eth0" ||
		r.ConfPath("sshd") != "/etc/conf.d/sshd" || r.LevelPath("default", "sshd") != "/etc/runlevels/default/sshd" {
		t.Fatalf("%+v", n)
	}
	for _, bad := range []string{"sshd.toml", ".hidden", "-x", "a b", ".."} {
		if _, ok := r.Name(bad); ok {
			t.Errorf("%q accepted", bad)
		}
	}
}
