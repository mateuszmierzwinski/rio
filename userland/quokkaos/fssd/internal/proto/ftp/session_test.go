package ftp

import (
	"strings"
	"testing"
	"time"
)

func TestIdleTimeoutCloses(t *testing.T) {
	cfg := fastConfig()
	cfg.IdleTimeout = 200 * time.Millisecond
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	start := time.Now()
	if code, _ := c.readAny(); code != 421 {
		t.Errorf("idle session got %d; want 421", code)
	}
	if time.Since(start) > 5*time.Second {
		t.Error("idle timeout far too late")
	}
}

func TestLoginTimeoutCloses(t *testing.T) {
	cfg := fastConfig()
	cfg.LoginTimeout = 200 * time.Millisecond
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	c.expect(200, "NOOP")
	c.expect(331, "USER alice")
	if code, _ := c.readAny(); code != 421 {
		t.Errorf("unauthenticated session got %d; want 421", code)
	}
}

func TestTransferOutlivesIdleTimeout(t *testing.T) {
	cfg := fastConfig()
	cfg.IdleTimeout = 300 * time.Millisecond
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	d := c.epsv()
	c.expect(150, "STOR /pub/slow.bin")
	for range 4 {
		time.Sleep(150 * time.Millisecond)
		_, _ = d.Write([]byte("chunk"))
	}
	_ = d.Close()
	c.read(226)
	if got := e.readFile(t, "pub", "slow.bin"); got != strings.Repeat("chunk", 4) {
		t.Errorf("slow upload = %q", got)
	}
}

func TestCommandWaitsForTransfer(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	d := c.epsv()
	c.expect(150, "STOR /pub/w.bin")
	if err := c.c.PrintfLine("SIZE /pub/w.bin"); err != nil {
		t.Fatal(err)
	}
	_, _ = d.Write([]byte("12345"))
	_ = d.Close()
	c.read(226)
	if got := c.read(213); got != "5" {
		t.Errorf("SIZE queued behind STOR = %q", got)
	}
}
