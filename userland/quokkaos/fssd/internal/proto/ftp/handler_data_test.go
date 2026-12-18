package ftp

import (
	"fmt"
	"io"
	"net"
	"strings"
	"testing"
	"time"
)

func TestPassiveListing(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "a.txt", "abc")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	d := c.pasv()
	c.expect(150, "LIST /pub")
	b, _ := io.ReadAll(d)
	_ = d.Close()
	c.read(226)
	if !strings.Contains(string(b), "a.txt") {
		t.Errorf("PASV LIST = %q", b)
	}
	if got := c.download("NLST /pub"); got != "a.txt\r\n" {
		t.Errorf("EPSV NLST = %q", got)
	}
}

func TestPassivePortRange(t *testing.T) {
	cfg := fastConfig()
	cfg.PassiveMin, cfg.PassiveMax = 51200, 51263
	cfg.PublicHost = "10.9.8.7"
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	msg := c.expect(227, "PASV")
	if !strings.Contains(msg, "(10,9,8,7,") {
		t.Errorf("227 does not advertise PublicHost: %q", msg)
	}
	var h [6]int
	addr := pasvAddr(t, msg)
	_, _ = fmt.Sscanf(addr, "%d.%d.%d.%d:%d", &h[0], &h[1], &h[2], &h[3], &h[4])
	if h[4] < 51200 || h[4] > 51263 {
		t.Errorf("passive port %d outside the range", h[4])
	}
}

func TestEPSVVariants(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(229, "EPSV 1")
	c.expect(522, "EPSV 2")
	c.expect(200, "EPSV ALL")
	c.expect(503, "PASV")
	c.expect(229, "EPSV")
}

func TestActiveModeOffByDefault(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(502, "PORT 127,0,0,1,200,10")
	c.expect(502, "EPRT |1|127.0.0.1|51210|")
}

func TestActiveModeWhenEnabled(t *testing.T) {
	cfg := fastConfig()
	cfg.AllowActive = true
	e := startServer(t, cfg)
	e.writeFile(t, "pub", "a.txt", "abc")
	c := dial(t, e.addr)
	if feat := c.expect(211, "FEAT"); !strings.Contains(feat, "EPRT") {
		t.Errorf("FEAT lacks EPRT: %q", feat)
	}
	c.login("alice", "wonderland")
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = ln.Close() }()
	port := ln.Addr().(*net.TCPAddr).Port
	c.expect(200, "PORT 127,0,0,1,%d,%d", port>>8, port&0xff)
	c.expect(150, "RETR /pub/a.txt")
	got := acceptAndRead(t, ln)
	c.read(226)
	if got != "abc" {
		t.Errorf("active RETR = %q", got)
	}
	c.expect(200, "EPRT |1|127.0.0.1|%d|", port)
	c.expect(150, "NLST /pub")
	if got := acceptAndRead(t, ln); got != "a.txt\r\n" {
		t.Errorf("active NLST = %q", got)
	}
	c.read(226)
	c.expect(501, "PORT 1,2,3")
}

// acceptAndRead takes the server's active-mode connection and reads it out.
func acceptAndRead(t *testing.T, ln net.Listener) string {
	t.Helper()
	_ = ln.(*net.TCPListener).SetDeadline(time.Now().Add(10 * time.Second))
	d, err := ln.Accept()
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = d.Close() }()
	b, _ := io.ReadAll(d)
	return string(b)
}
