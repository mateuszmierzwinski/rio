package rctools

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
)

func TestScriptLookupAndRoot(t *testing.T) {
	dir := t.TempDir()
	e := Env{Etc: dir}
	if err := os.MkdirAll(filepath.Join(dir, "init.d"), 0o755); err != nil {
		t.Fatal(err)
	}
	if got := e.Root().LevelPath("default", "sshd"); got != filepath.Join(dir, "runlevels", "default", "sshd") {
		t.Fatalf("level path %s", got)
	}
	if err := os.WriteFile(filepath.Join(dir, "init.d", "sshd"), []byte("#!/sbin/openrc-run\n"), 0o755); err != nil { // #nosec G306 -- fixture
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "init.d", "old.toml"), []byte("command=[]\n"), 0o644); err != nil { // #nosec G306 -- fixture
		t.Fatal(err)
	}
	if p, err := e.Script("sshd"); err != nil || !strings.HasSuffix(p, "init.d/sshd") {
		t.Fatalf("%s %v", p, err)
	}
	for _, bad := range []string{"../../etc/passwd", "nope", ""} {
		if _, err := e.Script(bad); !errors.Is(err, ErrNoService) {
			t.Errorf("%q: %v", bad, err)
		}
	}
	if s := e.Services(osfs.Files{}); len(s) != 1 || s[0] != "sshd" {
		t.Fatalf("services %v", s)
	}
}

func TestPrintStatuses(t *testing.T) {
	var b strings.Builder
	PrintStatuses(&b, []control.Status{{Name: "sshd", Runlevel: "default", State: "started"},
		{Name: "net", Runlevel: "boot", State: "started"}, {Name: "x", State: "stopped", Detail: "masked"}})
	out := b.String()
	if !strings.Contains(out, "Runlevel: boot\n net") || strings.Index(out, "boot") > strings.Index(out, "default") ||
		!strings.Contains(out, "Runlevel: unassigned") {
		t.Fatalf("%s", out)
	}
}
