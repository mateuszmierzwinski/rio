package fileops

import (
	"testing"
)

func TestInstallFile(t *testing.T) {
	b := ownersBench()
	b.FS.WriteFile("/src", "bin", 0o600)
	want(t, b.Run(installTool{}, "", "-v", "/src", "/dst"), 0, "'/src' -> '/dst'\n", "")
	if b.FS.Content("/dst") != "bin" || modeOf(t, b, "/dst") != 0o755 {
		t.Fatal("the default mode is 0755")
	}
	wantStatus(t, b.Run(installTool{}, "", "-m", "640", "-o", "bob", "-g", "staff", "/src", "/dst"), 0)
	if m := metaOf(t, b, "/dst"); modeOf(t, b, "/dst") != 0o640 || m.UID != 1000 || m.GID != 50 {
		t.Fatalf("%o %+v", modeOf(t, b, "/dst"), m)
	}
	wantStatus(t, b.Run(installTool{}, "", "-m", "u=rw,go=r", "/src", "/sym"), 0)
	if modeOf(t, b, "/sym") != 0o644 {
		t.Fatal("a symbolic mode")
	}
}

func TestInstallLeadingAndTarget(t *testing.T) {
	b := ownersBench()
	b.FS.WriteFile("/src", "bin", 0o600)
	want(t, b.Run(installTool{}, "", "-Dv", "/src", "/opt/x/bin/tool"), 0,
		"install: creating directory '/opt'\ninstall: creating directory '/opt/x'\ninstall: creating directory '/opt/x/bin'\n"+
			"'/src' -> '/opt/x/bin/tool'\n", "")
	wantStatus(t, b.Run(installTool{}, "", "-D", "-t", "/usr/share/x", "/src"), 0)
	if b.FS.Content("/usr/share/x/src") != "bin" {
		t.Fatal("-D -t")
	}
}

func TestInstallDirectories(t *testing.T) {
	b := ownersBench()
	want(t, b.Run(installTool{}, "", "-dv", "-m", "700", "/a/b"), 0,
		"install: creating directory '/a'\ninstall: creating directory '/a/b'\n", "")
	if modeOf(t, b, "/a/b") != 0o700 {
		t.Fatal("-d -m")
	}
	want(t, b.Run(installTool{}, "", "-d"), 1, "", "install: missing file operand\nTry 'install --help' for more information.\n")
}

func TestInstallErrors(t *testing.T) {
	b := ownersBench()
	b.FS.WriteFile("/src", "bin", 0o600)
	b.FS.MkdirAll("/dir")
	want(t, b.Run(installTool{}, "", "-o", "nobody", "/src", "/x"), 1, "", "install: invalid user 'nobody'\n")
	want(t, b.Run(installTool{}, "", "-g", "nogroup", "/src", "/x"), 1, "", "install: invalid group 'nogroup'\n")
	want(t, b.Run(installTool{}, "", "-m", "9", "/src", "/x"), 1, "", "install: invalid mode '9'\n")
	want(t, b.Run(installTool{}, "", "/dir", "/x"), 1, "", "install: omitting directory '/dir'\n")
	want(t, b.Run(installTool{}, "", "/none", "/x"), 1, "", "install: cannot stat '/none': No such file or directory\n")
	wantStatus(t, b.Run(installTool{}, "", "-Z", "/src", "/x"), 2)
}

func TestInstallReplacesALinkRatherThanWritingThroughIt(t *testing.T) {
	b := ownersBench()
	b.FS.WriteFile("/src", "new", 0o600)
	b.FS.WriteFile("/victim", "secret", 0o600)
	_ = b.FS.Symlink("/victim", "/dst")
	wantStatus(t, b.Run(installTool{}, "", "/src", "/dst"), 0)
	if b.FS.Content("/victim") != "secret" || isSymlink(lstat(t, b, "/dst")) || b.FS.Content("/dst") != "new" {
		t.Fatal("install wrote through the link")
	}
}
