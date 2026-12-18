package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestChmodOctalAndSymbolic(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "", 0o644)
	want(t, b.Run(chmodTool{}, "", "-v", "755", "/f"), 0,
		"mode of '/f' changed from 0644 (rw-r--r--) to 0755 (rwxr-xr-x)\n", "")
	want(t, b.Run(chmodTool{}, "", "-v", "755", "/f"), 0, "mode of '/f' retained as 0755 (rwxr-xr-x)\n", "")
	want(t, b.Run(chmodTool{}, "", "-c", "755", "/f"), 0, "", "")
	want(t, b.Run(chmodTool{}, "", "-c", "u+s,g-x,o=", "/f"), 0,
		"mode of '/f' changed from 0755 (rwxr-xr-x) to 4740 (rwsr-----)\n", "")
}

func TestChmodDashModes(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "", 0o755)
	wantStatus(t, b.Run(chmodTool{}, "", "-w", "/f"), 0)
	if modeOf(t, b, "/f") != 0o555 {
		t.Fatalf("-w: %o", modeOf(t, b, "/f"))
	}
	wantStatus(t, b.Run(chmodTool{}, "", "-x,u+w", "-v", "/f"), 0)
	if modeOf(t, b, "/f") != 0o644 {
		t.Fatalf("-x,u+w: %o", modeOf(t, b, "/f"))
	}
}

func TestChmodErrors(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "", 0o644)
	want(t, b.Run(chmodTool{}, "", "u+q", "/f"), 1, "", "chmod: invalid mode: 'u+q'\n")
	want(t, b.Run(chmodTool{}, "", "755", "/none"), 1, "", "chmod: cannot access '/none': No such file or directory\n")
	want(t, b.Run(chmodTool{}, "", "-f", "755", "/none"), 1, "", "")
	want(t, b.Run(chmodTool{}, "", "755"), 1, "", "chmod: missing operand after '755'\nTry 'chmod --help' for more information.\n")
	want(t, b.Run(chmodTool{}, ""), 1, "", "chmod: missing operand\nTry 'chmod --help' for more information.\n")
	wantStatus(t, b.Run(chmodTool{}, "", "-Q", "755", "/f"), 2)
}

func TestChmodReference(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/ref", "", 0o600)
	b.FS.WriteFile("/f", "", 0o644)
	wantStatus(t, b.Run(chmodTool{}, "", "--reference=/ref", "/f"), 0)
	if modeOf(t, b, "/f") != 0o600 {
		t.Fatal("--reference")
	}
	want(t, b.Run(chmodTool{}, "", "--reference=/none", "/f"), 1, "",
		"chmod: failed to get attributes of '/none': No such file or directory\n")
}

func TestChmodRecursive(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/d/s/f", "", 0o600)
	want(t, b.Run(chmodTool{}, "", "-Rc", "go+rX", "/d"), 0,
		"mode of '/d/s/f' changed from 0600 (rw-------) to 0644 (rw-r--r--)\n", "")
	if modeOf(t, b, "/d/s") != 0o755 {
		t.Fatal("X on a directory")
	}
}
