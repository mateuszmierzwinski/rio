package ftp

import (
	"strings"
	"testing"
)

// pwd is the working directory a PWD answers, unquoted.
func (c *client) pwd() string {
	c.t.Helper()
	msg := c.expect(257, "PWD")
	return msg[1:strings.LastIndex(msg, `"`)]
}

func TestNavigation(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "sub/inner/f.txt", "x")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(250, "CWD pub")
	c.expect(250, "XCWD sub/inner")
	if got := c.pwd(); got != "/pub/sub/inner" {
		t.Errorf("PWD = %q", got)
	}
	c.expect(200, "CDUP")
	c.expect(200, "CDUP")
	if got := c.pwd(); got != "/pub" {
		t.Errorf("PWD = %q", got)
	}
	c.expect(200, "CDUP")
	c.expect(200, "CDUP") // at "/" CDUP stays there
	if got := c.pwd(); got != "/" {
		t.Errorf("PWD = %q", got)
	}
	c.expect(250, "CWD /pub/../docs")
	if got := c.pwd(); got != "/docs" {
		t.Errorf("PWD = %q", got)
	}
}

func TestNavigationRefusals(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "file.txt", "x")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(550, "CWD private") // bob's share
	c.expect(550, "CWD /nosuch")
	c.expect(550, "CWD /pub/missing")
	c.expect(550, "CWD /pub/file.txt")
	c.expect(501, "CWD")
	if got := c.pwd(); got != "/" {
		t.Errorf("PWD after refusals = %q", got)
	}
}
