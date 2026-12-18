package ftp

import (
	"strings"
	"testing"
)

func TestRootListsOnlyCallersShares(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	if got := c.download("NLST"); got != "docs\r\npub\r\n" {
		t.Errorf("NLST / = %q", got)
	}
	list := c.download("LIST -la")
	if !strings.Contains(list, "dr-xr-xr-x") || !strings.Contains(list, "drwxr-xr-x") {
		t.Errorf("LIST / modes wrong: %q", list)
	}
	if strings.Contains(list, "private") {
		t.Error("root lists a share alice may not use")
	}
	mlsd := c.download("MLSD /")
	if !strings.Contains(mlsd, "type=dir;") || !strings.Contains(mlsd, "perm=celmp; pub\r\n") ||
		!strings.Contains(mlsd, "perm=el; docs\r\n") {
		t.Errorf("MLSD / = %q", mlsd)
	}
}

func TestShareListings(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "b.txt", "hello")
	e.writeFile(t, "pub", "dir/x", "")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(250, "CWD pub")
	mlsd := c.download("MLSD")
	if !strings.Contains(mlsd, "type=file;size=5;") || !strings.Contains(mlsd, "perm=adfrw; b.txt\r\n") ||
		!strings.Contains(mlsd, "perm=cdeflmp; dir\r\n") {
		t.Errorf("MLSD = %q", mlsd)
	}
	if got := c.download("LIST b.txt"); !strings.HasPrefix(got, "-rw-r--r-- 1 fssd fssd") {
		t.Errorf("LIST of a file = %q", got)
	}
	mlst := c.expect(250, "MLST b.txt")
	if !strings.Contains(mlst, "type=file;size=5;") || !strings.Contains(mlst, " /pub/b.txt") {
		t.Errorf("MLST = %q", mlst)
	}
	if mlst := c.expect(250, "MLST /"); !strings.Contains(mlst, "type=dir;perm=el; /") {
		t.Errorf("MLST / = %q", mlst)
	}
	c.epsv()
	c.expect(501, "MLSD b.txt")
	c.expect(550, "MLSD /pub/missing")
	c.expect(550, "MLST missing")
}

func TestListWithoutDataConnection(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(425, "LIST")
	c.expect(425, "MLSD")
}
