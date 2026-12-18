package ftp

import (
	"strings"
	"testing"
)

func TestPreLoginCommands(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.expect(215, "SYST")
	feat := c.expect(211, "FEAT")
	for _, f := range []string{"EPSV", "MLST type*;size*;modify*;perm*;", "REST STREAM", "SIZE", "MDTM", "UTF8"} {
		if !strings.Contains(feat, f) {
			t.Errorf("FEAT lacks %q: %q", f, feat)
		}
	}
	if strings.Contains(feat, "EPRT") {
		t.Error("FEAT offers EPRT with active mode off")
	}
	c.expect(200, "OPTS UTF8 ON")
	c.expect(200, "NOOP")
	c.expect(501, "OPTS FOO")
	for _, cmd := range []string{"PWD", "LIST", "CWD pub", "RETR x", "PASV", "STAT", "HELP"} {
		c.expect(530, "%s", cmd)
	}
	c.expect(221, "QUIT")
}

func TestLoginSucceedsAndPassesAddress(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.expect(503, "PASS early")
	c.login("alice", "wonderland")
	c.expect(530, "USER bob")
	c.expect(503, "PASS again")
	if got := c.expect(257, "PWD"); !strings.HasPrefix(got, `"/"`) {
		t.Errorf("PWD = %q", got)
	}
	e.auth.mu.Lock()
	defer e.auth.mu.Unlock()
	if e.auth.lastFrom != "127.0.0.1" {
		t.Errorf("Authenticator got from=%q; want 127.0.0.1", e.auth.lastFrom)
	}
}

func TestWrongPasswordThenRetry(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.expect(331, "USER alice")
	c.expect(530, "PASS nope")
	c.expect(503, "PASS wonderland") // USER must be sent again
	c.login("alice", "wonderland")
}

func TestAnonymousRefused(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.expect(530, "USER anonymous")
	c.expect(530, "USER FTP")
	c.expect(501, "USER")
	if e.auth.calls.Load() != 0 {
		t.Error("anonymous login reached the Authenticator")
	}
}

func TestAuthenticatorFaultIsGeneric(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.expect(331, "USER broken")
	msg := c.expect(421, "PASS x")
	if strings.Contains(msg, "/var") || strings.Contains(msg, "permission") {
		t.Errorf("reply leaks the error: %q", msg)
	}
	if !c.closedByServer() {
		t.Error("connection left open")
	}
}

func TestSessionSettings(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(200, "TYPE I")
	c.expect(200, "TYPE A")
	c.expect(200, "TYPE L 8")
	c.expect(504, "TYPE E")
	c.expect(200, "MODE S")
	c.expect(504, "MODE B")
	c.expect(200, "STRU F")
	c.expect(504, "STRU R")
	c.expect(202, "ALLO 100")
	c.expect(502, "SITE CHMOD 777 x")
	c.expect(502, "XYZZ")
	c.expect(200, "OPTS MLST type;size;")
	if help := c.expect(214, "HELP"); !strings.Contains(help, "MLSD") {
		t.Errorf("HELP = %q", help)
	}
	if st := c.expect(211, "STAT"); !strings.Contains(st, "alice") {
		t.Errorf("STAT = %q", st)
	}
}

func TestStatPathListsOverControl(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "a.txt", "abc")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	if st := c.expect(213, "STAT /pub"); !strings.Contains(st, "a.txt") {
		t.Errorf("STAT /pub = %q", st)
	}
	c.expect(550, "STAT /nope")
}
