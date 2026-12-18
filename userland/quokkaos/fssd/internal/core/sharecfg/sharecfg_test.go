package sharecfg

import (
	"context"
	"errors"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/localfs"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config/configtest"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// fakeMounts maps drive IDs to directories.
type fakeMounts map[string]struct {
	dir string
	ro  bool
}

func (m fakeMounts) MountPoint(id string) (string, bool, bool) {
	e, ok := m[id]
	return e.dir, e.ro, ok
}

// localTrees is the real confined Tree.
type localTrees struct{}

func (localTrees) New(dir string, perm fsys.Perm) (fsys.Tree, error) { return localfs.New(dir, perm) }

type fixture struct {
	svc  Service
	dir  shares.Directory
	repo *configtest.Memory
	root string
}

func newFixture(t *testing.T) fixture {
	t.Helper()
	root := t.TempDir()
	for _, d := range []string{"media/films", "boot", "ro"} {
		_ = os.MkdirAll(filepath.Join(root, d), 0o755)
	}
	m := fakeMounts{"d1": {dir: root}, "dro": {dir: filepath.Join(root, "ro"), ro: true}}
	repo := configtest.New(config.Document{Users: []config.User{{Name: "alice"}, {Name: "bob"}, {Name: "admin", Admin: true}}})
	return fixture{svc: New(repo, m, localTrees{}), dir: NewDirectory(repo, m, localTrees{}), repo: repo, root: root}
}

func share(name, path string, protos []shares.Protocol, grants map[string]config.Access) config.Share {
	return config.Share{Name: name, Drive: "d1", Path: path, Protocols: protos, Grants: grants}
}

var (
	ctx   = context.Background()
	alice = auth.Principal{User: "alice"}
	bob   = auth.Principal{User: "bob"}
	admin = auth.Principal{User: "admin", Admin: true}
	all   = []shares.Protocol{shares.HTTP, shares.FTP, shares.TFTP, shares.WebDAV, shares.S3}
)

func TestCreateValidates(t *testing.T) {
	f := newFixture(t)
	cases := map[string]config.Share{
		"name":     share("../x", "media", nil, nil),
		"path":     share("m", "../etc", nil, nil),
		"nodrive":  {Name: "m"},
		"protocol": share("m", "media", []shares.Protocol{"gopher"}, nil),
		"nodir":    share("m", "missing", nil, nil),
		"user":     share("m", "media", nil, map[string]config.Access{"ghost": config.AccessRead}),
		"access":   share("m", "media", nil, map[string]config.Access{"bob": "root"}),
	}
	want := map[string]error{
		"name": ErrInvalidName, "path": ErrInvalidPath, "nodrive": ErrNoDrive, "protocol": ErrUnknownProtocol,
		"nodir": ErrNoDirectory, "user": ErrUnknownUser, "access": ErrInvalidAccess,
	}
	for k, sh := range cases {
		if err := f.svc.Create(sh); !errors.Is(err, want[k]) {
			t.Errorf("%s: err = %v; want %v", k, err, want[k])
		}
	}
}

func TestCreateCleansAndRefusesDuplicates(t *testing.T) {
	f := newFixture(t)
	if err := f.svc.Create(share("Media", "/media//films/", []shares.Protocol{shares.FTP, shares.HTTP, shares.FTP}, nil)); err != nil {
		t.Fatal(err)
	}
	got, _ := f.svc.Get("media")
	if got.Path != "media/films" || len(got.Protocols) != 2 || got.Protocols[0] != shares.FTP {
		t.Fatalf("%+v", got)
	}
	if err := f.svc.Create(share("MEDIA", "media", nil, nil)); !errors.Is(err, ErrExists) {
		t.Fatal("case-insensitive duplicate accepted")
	}
	// A share on an unmounted drive is accepted (checked when opened).
	if err := f.svc.Create(config.Share{Name: "later", Drive: "unplugged", Path: "x"}); err != nil {
		t.Fatal(err)
	}
}

func TestUpdateRenameKeepsBoot(t *testing.T) {
	f := newFixture(t)
	_ = f.svc.Create(share("boot", "boot", []shares.Protocol{shares.TFTP}, nil))
	_ = f.svc.Create(share("other", "media", nil, nil))
	if err := f.svc.SetBootShare("boot"); err != nil {
		t.Fatal(err)
	}
	if err := f.svc.Update("boot", share("netboot", "boot", []shares.Protocol{shares.TFTP}, nil)); err != nil {
		t.Fatal(err)
	}
	if f.svc.BootShare() != "netboot" {
		t.Fatalf("boot = %q", f.svc.BootShare())
	}
	if err := f.svc.Update("netboot", share("other", "boot", nil, nil)); !errors.Is(err, ErrExists) {
		t.Fatal("rename onto another share")
	}
	if err := f.svc.Update("netboot", share("netboot", "boot", []shares.Protocol{shares.HTTP}, nil)); err != nil {
		t.Fatal(err)
	}
	if f.svc.BootShare() != "" {
		t.Fatal("boot share kept without TFTP")
	}
	if err := f.svc.Update("ghost", share("ghost", "boot", nil, nil)); !errors.Is(err, ErrNotFound) {
		t.Fatal("update missing")
	}
}

func TestBootChoiceAndDelete(t *testing.T) {
	f := newFixture(t)
	_ = f.svc.Create(share("media", "media", []shares.Protocol{shares.HTTP}, nil))
	_ = f.svc.Create(share("boot", "boot", []shares.Protocol{shares.TFTP}, nil))
	if err := f.svc.SetBootShare("media"); !errors.Is(err, ErrBootNeedsTFTP) {
		t.Fatal("boot without TFTP")
	}
	if err := f.svc.SetBootShare("ghost"); !errors.Is(err, ErrNotFound) {
		t.Fatal("boot missing")
	}
	_ = f.svc.SetBootShare("boot")
	if err := f.svc.Delete("boot"); err != nil || f.svc.BootShare() != "" {
		t.Fatal("delete kept boot")
	}
	if err := f.svc.Delete("boot"); !errors.Is(err, ErrNotFound) {
		t.Fatal("double delete")
	}
	if err := f.svc.SetBootShare(""); err != nil || len(f.svc.List()) != 1 {
		t.Fatal("clear boot")
	}
}

func TestDirs(t *testing.T) {
	f := newFixture(t)
	_ = os.WriteFile(filepath.Join(f.root, "file.txt"), nil, 0o600)
	d, err := f.svc.Dirs("d1", "")
	if err != nil || len(d) != 3 {
		t.Fatalf("%v %v", d, err)
	}
	if _, err := f.svc.Dirs("nope", ""); !errors.Is(err, ErrDriveNotMounted) {
		t.Fatal("unmounted")
	}
	if _, err := f.svc.Dirs("d1", "../.."); !errors.Is(err, ErrNoDirectory) {
		t.Fatal("escape")
	}
}

func enableAll(f fixture) {
	_ = f.repo.Update(func(d *config.Document) error {
		for p, c := range d.Protocols {
			c.Enabled = true
			d.Protocols[p] = c
		}
		return nil
	})
}

func TestDirectoryExplicitGrantsOnly(t *testing.T) {
	f := newFixture(t)
	enableAll(f)
	_ = f.svc.Create(share("media", "media", all, map[string]config.Access{"alice": config.AccessWrite, "bob": config.AccessRead}))
	tr, err := f.dir.Open(ctx, alice, shares.FTP, "media")
	if err != nil || tr.Perm() != fsys.PermWrite {
		t.Fatalf("alice: %v", err)
	}
	tr, err = f.dir.Open(ctx, bob, shares.WebDAV, "MEDIA")
	if err != nil || tr.Perm() != fsys.PermRead {
		t.Fatalf("bob: %v", err)
	}
	if _, err := f.dir.Open(ctx, admin, shares.HTTP, "media"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("admin has implicit access")
	}
	if _, err := f.dir.Open(ctx, auth.Principal{}, shares.HTTP, "media"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("anonymous access")
	}
	v, _ := f.dir.Shares(ctx, bob, shares.S3)
	if len(v) != 1 || v[0].Perm != fsys.PermRead {
		t.Fatalf("views %+v", v)
	}
}

func TestDirectoryProtocolGates(t *testing.T) {
	f := newFixture(t)
	_ = f.svc.Create(share("media", "media", []shares.Protocol{shares.HTTP, shares.FTP}, map[string]config.Access{"alice": config.AccessRead}))
	if _, err := f.dir.Open(ctx, alice, shares.FTP, "media"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("FTP disabled globally but share opened")
	}
	if v, _ := f.dir.Shares(ctx, alice, shares.FTP); len(v) != 0 {
		t.Fatal("listed over a disabled protocol")
	}
	if _, err := f.dir.Open(ctx, alice, shares.HTTP, "media"); err != nil {
		t.Fatal("HTTP is always on globally")
	}
	enableAll(f)
	if _, err := f.dir.Open(ctx, alice, shares.WebDAV, "media"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("protocol not on the share")
	}
	if _, err := f.dir.Open(ctx, alice, shares.HTTP, "nope"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("missing share")
	}
}

func TestDirectoryReadOnlyDriveCapsWrite(t *testing.T) {
	f := newFixture(t)
	_ = f.svc.Create(config.Share{Name: "ro", Drive: "dro", Protocols: []shares.Protocol{shares.HTTP}, Grants: map[string]config.Access{"alice": config.AccessWrite}})
	tr, err := f.dir.Open(ctx, alice, shares.HTTP, "ro")
	if err != nil || tr.Perm() != fsys.PermRead {
		t.Fatalf("perm on ro drive: %v", err)
	}
}

func TestDirectoryUnmountedAndMissingDir(t *testing.T) {
	f := newFixture(t)
	_ = f.svc.Create(config.Share{Name: "gone", Drive: "unplugged", Protocols: []shares.Protocol{shares.HTTP}, Grants: map[string]config.Access{"alice": config.AccessRead}})
	_ = f.svc.Create(share("media", "media", []shares.Protocol{shares.HTTP}, map[string]config.Access{"alice": config.AccessRead}))
	if _, err := f.dir.Open(ctx, alice, shares.HTTP, "gone"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("unmounted drive opened")
	}
	_ = os.RemoveAll(filepath.Join(f.root, "media"))
	if _, err := f.dir.Open(ctx, alice, shares.HTTP, "media"); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("missing dir opened")
	}
}

func TestBootTree(t *testing.T) {
	f := newFixture(t)
	if _, err := f.dir.Boot(ctx); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("no boot share")
	}
	_ = f.svc.Create(share("boot", "boot", []shares.Protocol{shares.TFTP}, map[string]config.Access{"alice": config.AccessWrite}))
	_ = f.svc.SetBootShare("boot")
	if _, err := f.dir.Boot(ctx); !errors.Is(err, shares.ErrNoShare) {
		t.Fatal("TFTP disabled globally")
	}
	enableAll(f)
	tr, err := f.dir.Boot(ctx)
	if err != nil || tr.Perm() != fsys.PermRead {
		t.Fatalf("boot: %v", err)
	}
	c, cancel := context.WithCancel(ctx)
	cancel()
	if _, err := f.dir.Boot(c); err == nil {
		t.Fatal("cancelled")
	}
	if _, err := f.dir.Open(c, alice, shares.HTTP, "boot"); err == nil {
		t.Fatal("cancelled")
	}
	if _, err := f.dir.Shares(c, alice, shares.HTTP); err == nil {
		t.Fatal("cancelled")
	}
}

func TestOverlappingSharesRefused(t *testing.T) {
	f := newFixture(t)
	_ = os.MkdirAll(filepath.Join(f.root, "media2"), 0o755)
	if err := f.svc.Create(share("media", "media", nil, nil)); err != nil {
		t.Fatal(err)
	}
	for _, p := range []string{"media", "media/films", "", "/"} {
		if err := f.svc.Create(share("x", p, nil, nil)); !errors.Is(err, ErrOverlap) {
			t.Errorf("path %q: err = %v", p, err)
		}
	}
	if err := f.svc.Create(share("m2", "media2", nil, nil)); err != nil {
		t.Fatal("sibling with a common prefix refused")
	}
	if err := f.svc.Create(config.Share{Name: "other", Drive: "dro", Path: ""}); err != nil {
		t.Fatal("another drive refused")
	}
	if err := f.svc.Update("m2", share("m2", "media/films", nil, nil)); !errors.Is(err, ErrOverlap) {
		t.Fatal("update onto an overlap accepted")
	}
	if err := f.svc.Update("media", share("media", "media/films", nil, nil)); err != nil {
		t.Fatal("a share may move inside its own old directory")
	}
}

func TestRoots(t *testing.T) {
	f := newFixture(t)
	_ = f.svc.Create(share("media", "media", nil, nil))
	_ = f.svc.Create(share("boot", "boot", nil, nil))
	_ = f.svc.Create(config.Share{Name: "gone", Drive: "unplugged", Path: "x"})
	r := f.svc.Roots()
	if len(r) != 2 || r[0] != filepath.Join(f.root, "boot") {
		t.Fatalf("%v", r)
	}
}
