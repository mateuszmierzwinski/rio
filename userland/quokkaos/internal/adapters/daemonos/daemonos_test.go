package daemonos

import (
	"os"
	"path/filepath"
	"testing"
)

func TestPidfilesRefuseLinksAndLowPids(t *testing.T) {
	dir := t.TempDir()
	p := filepath.Join(dir, "x.pid")
	if err := (Pids{}).Write(p, 1234); err != nil {
		t.Fatal(err)
	}
	if pid, err := (Pids{}).Read(p); err != nil || pid != 1234 {
		t.Fatalf("%d %v", pid, err)
	}
	for _, content := range []string{"1\n", "-1\n", "0", "abc", "99999999"} {
		if err := os.WriteFile(p, []byte(content), 0o600); err != nil {
			t.Fatal(err)
		}
		if pid, err := (Pids{}).Read(p); err == nil {
			t.Errorf("%q read as %d", content, pid)
		}
	}
	victim := filepath.Join(dir, "victim")
	if err := os.WriteFile(victim, []byte("4321\n"), 0o600); err != nil {
		t.Fatal(err)
	}
	link := filepath.Join(dir, "link.pid")
	if err := os.Symlink(victim, link); err != nil {
		t.Fatal(err)
	}
	if _, err := (Pids{}).Read(link); err == nil {
		t.Error("a symlinked pidfile was read")
	}
	if err := (Pids{}).Write(link, 99); err == nil {
		t.Error("a symlinked pidfile was written")
	}
	if b, _ := os.ReadFile(victim); string(b) != "4321\n" {
		t.Fatalf("the link's target was changed: %q", b)
	}
	if err := (Pids{}).Remove(filepath.Join(dir, "none")); err != nil {
		t.Fatal(err)
	}
}
