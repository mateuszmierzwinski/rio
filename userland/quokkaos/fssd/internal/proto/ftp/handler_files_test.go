package ftp

import (
	"os"
	"path/filepath"
	"testing"
	"time"
)

func TestSizeAndMdtm(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "f.txt", "12345")
	when := time.Date(2026, 3, 4, 5, 6, 7, 0, time.UTC)
	_ = os.Chtimes(filepath.Join(e.dirs["pub"], "f.txt"), when, when)
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	if got := c.expect(213, "SIZE /pub/f.txt"); got != "5" {
		t.Errorf("SIZE = %q", got)
	}
	if got := c.expect(213, "MDTM /pub/f.txt"); got != "20260304050607" {
		t.Errorf("MDTM = %q", got)
	}
	c.expect(550, "SIZE /pub")
	c.expect(550, "SIZE /pub/none")
	c.expect(550, "MDTM /")
}

func TestMkdirRmdirDelete(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "f.txt", "x")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(250, "CWD /pub")
	if got := c.expect(257, "MKD new"); got != `"/pub/new" created.` {
		t.Errorf("MKD = %q", got)
	}
	c.expect(550, "MKD new")
	c.expect(257, "XMKD new/inner")
	c.expect(550, "RMD new")
	c.expect(550, "RMD f.txt")
	c.expect(550, "DELE new")
	c.expect(250, "XRMD new/inner")
	c.expect(250, "RMD new")
	c.expect(250, "DELE f.txt")
	c.expect(550, "DELE f.txt")
	if names := e.readDirNames(t, "pub"); names != ".fssd" && names != "" {
		t.Errorf("left behind: %q", names)
	}
}

func TestRename(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "a.txt", "A")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(503, "RNTO b.txt")
	c.expect(550, "RNFR /pub/none")
	c.expect(350, "RNFR /pub/a.txt")
	c.expect(250, "RNTO /pub/b.txt")
	if got := e.readFile(t, "pub", "b.txt"); got != "A" {
		t.Errorf("renamed file = %q", got)
	}
	c.expect(350, "RNFR /pub/b.txt")
	c.expect(200, "NOOP")
	c.expect(503, "RNTO /pub/c.txt") // RNTO must follow RNFR at once
	c.expect(350, "RNFR /pub/b.txt")
	c.expect(553, "RNTO /docs/b.txt") // another share
	c.expect(350, "RNFR /pub/b.txt")
	c.expect(550, "RNTO /")
}

func TestRenameAcrossShares(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "private", "p.txt", "P")
	c := dial(t, e.addr)
	c.login("bob", "builder")
	c.expect(350, "RNFR /private/p.txt")
	c.expect(553, "RNTO /pub/p.txt")
	if got := e.readFile(t, "private", "p.txt"); got != "P" {
		t.Errorf("source changed: %q", got)
	}
}

func TestWritesAtRootRefused(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(550, "MKD /newshare")
	c.expect(550, "MKD /pub")
	c.expect(550, "DELE /pub")
	c.expect(550, "RNFR /")
	c.epsv()
	c.expect(550, "STOR /x.txt")
	c.expect(550, "STOR /pub")
	c.expect(550, "RETR /pub")
}
