package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// ownersBench is a bench with root, bob (1000, group users) and the
// groups root, users (100) and staff (50).
func ownersBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/passwd", "root:x:0:0:root:/root:/bin/sh\nbob:x:1000:100::/home/bob:/bin/sh\n", 0o644)
	b.FS.WriteFile("/etc/group", "root:x:0:\nstaff:x:50:\nusers:x:100:bob\n", 0o644)
	b.FS.WriteFile("/f", "", 0o644)
	return b
}

func TestChownSpecs(t *testing.T) {
	b := ownersBench()
	want(t, b.Run(chownTool{}, "", "-v", "bob", "/f"), 0, "changed ownership of '/f' from root to bob\n", "")
	want(t, b.Run(chownTool{}, "", "-v", ":staff", "/f"), 0, "changed group of '/f' from root to staff\n", "")
	want(t, b.Run(chownTool{}, "", "-v", "root:root", "/f"), 0,
		"changed ownership of '/f' from bob:staff to root:root\n", "")
	want(t, b.Run(chownTool{}, "", "-v", "bob:", "/f"), 0, "changed ownership of '/f' from root:root to bob:users\n", "")
	want(t, b.Run(chownTool{}, "", "-v", "1000:100", "/f"), 0, "ownership of '/f' retained as bob:users\n", "")
	want(t, b.Run(chownTool{}, "", "-c", "1000:100", "/f"), 0, "", "")
	want(t, b.Run(chownTool{}, "", "7:8", "/f"), 0, "", "")
	if m := metaOf(t, b, "/f"); m.UID != 7 || m.GID != 8 {
		t.Fatalf("%+v", m)
	}
}

func TestChownErrors(t *testing.T) {
	b := ownersBench()
	want(t, b.Run(chownTool{}, "", "nobody", "/f"), 1, "", "chown: invalid user: 'nobody'\n")
	want(t, b.Run(chownTool{}, "", "bob:nogroup", "/f"), 1, "", "chown: invalid group: 'bob:nogroup'\n")
	want(t, b.Run(chownTool{}, "", "bob", "/none"), 1, "", "chown: cannot access '/none': No such file or directory\n")
	want(t, b.Run(chownTool{}, "", "-f", "bob", "/none"), 1, "", "")
	want(t, b.Run(chownTool{}, "", "bob"), 1, "", "chown: missing operand after 'bob'\nTry 'chown --help' for more information.\n")
	wantStatus(t, b.Run(chownTool{}, "", "-W", "bob", "/f"), 2)
	env := envOf(b)
	env.FS = failingChown{b.FS}
	var errOut stringsBuilder
	env.Stderr = &errOut
	if (chownTool{}).Run(t.Context(), env, []string{"bob", "/f"}) != 1 ||
		errOut.String() != "chown: changing ownership of '/f': Operation not permitted\n" {
		t.Fatalf("%q", errOut.String())
	}
}

func TestChownNoDereferenceAndRecursive(t *testing.T) {
	b := ownersBench()
	_ = b.FS.Symlink("/f", "/l")
	wantStatus(t, b.Run(chownTool{}, "", "-h", "bob", "/l"), 0)
	if metaOf(t, b, "/l").UID != 1000 || metaOf(t, b, "/f").UID != 0 {
		t.Fatal("-h changed the target")
	}
	wantStatus(t, b.Run(chownTool{}, "", "bob", "/l"), 0)
	if metaOf(t, b, "/f").UID != 1000 {
		t.Fatal("a plain chown follows the link")
	}
	b.FS.WriteFile("/d/g", "", 0o644)
	wantStatus(t, b.Run(chownTool{}, "", "-R", "bob:staff", "/d"), 0)
	if m := metaOf(t, b, "/d/g"); m.UID != 1000 || m.GID != 50 {
		t.Fatal("-R")
	}
}

func TestChownReference(t *testing.T) {
	b := ownersBench()
	b.FS.WriteFile("/ref", "", 0o644)
	_ = b.FS.Chown("/ref", 1000, 50)
	wantStatus(t, b.Run(chownTool{}, "", "--reference=/ref", "/f"), 0)
	if m := metaOf(t, b, "/f"); m.UID != 1000 || m.GID != 50 {
		t.Fatal("--reference")
	}
}

func TestChgrp(t *testing.T) {
	b := ownersBench()
	want(t, b.Run(chgrpTool{}, "", "-v", "users", "/f"), 0, "changed group of '/f' from root to users\n", "")
	want(t, b.Run(chgrpTool{}, "", "-v", "100", "/f"), 0, "group of '/f' retained as users\n", "")
	if metaOf(t, b, "/f").UID != 0 {
		t.Fatal("chgrp changed the owner")
	}
	want(t, b.Run(chgrpTool{}, "", "bob", "/f"), 1, "", "chgrp: invalid group: 'bob'\n")
	b.FS.WriteFile("/ref", "", 0o644)
	_ = b.FS.Chown("/ref", 1000, 50)
	wantStatus(t, b.Run(chgrpTool{}, "", "--reference=/ref", "/f"), 0)
	if m := metaOf(t, b, "/f"); m.UID != 0 || m.GID != 50 {
		t.Fatal("--reference")
	}
	want(t, b.Run(chgrpTool{}, ""), 1, "", "chgrp: missing operand\nTry 'chgrp --help' for more information.\n")
}
