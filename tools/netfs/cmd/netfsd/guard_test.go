package main

import (
	"net"
	"testing"
	"time"
)

func TestAllowlist(t *testing.T) {
	a, err := parseAllow("192.168.86.247, 10.0.0.0/8")
	if err != nil {
		t.Fatal(err)
	}
	ok := map[string]bool{"192.168.86.247": true, "192.168.86.248": false, "10.1.2.3": true, "::ffff:10.1.2.3": true}
	for ip, want := range ok {
		if got := a.permits(&net.TCPAddr{IP: net.ParseIP(ip)}); got != want {
			t.Errorf("%s: %v, want %v", ip, got, want)
		}
	}
	if _, err := parseAllow("not-an-ip"); err == nil {
		t.Error("garbage accepted")
	}
	if !(allowlist{}).permits(&net.TCPAddr{IP: net.ParseIP("1.2.3.4")}) {
		t.Error("empty list should permit")
	}
}

func TestGuardRefusesOutsidersAndBoundsConnections(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	g := guard(ln, allowlist{}, 1)
	defer g.Close()
	accepted := make(chan net.Conn, 2)
	go func() {
		for {
			c, err := g.Accept()
			if err != nil {
				return
			}
			accepted <- c
		}
	}()
	c1, _ := net.Dial("tcp", ln.Addr().String())
	defer c1.Close()
	first := <-accepted
	c2, _ := net.Dial("tcp", ln.Addr().String())
	defer c2.Close()
	select {
	case <-accepted:
		t.Fatal("second connection accepted past the limit")
	case <-time.After(100 * time.Millisecond):
	}
	first.Close()
	select {
	case c := <-accepted:
		c.Close()
	case <-time.After(2 * time.Second):
		t.Fatal("slot not given back on close")
	}
}

func TestGuardDropsDisallowed(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	a, _ := parseAllow("192.0.2.1")
	g := guard(ln, a, 4)
	defer g.Close()
	got := make(chan net.Conn, 1)
	go func() {
		if c, err := g.Accept(); err == nil {
			got <- c
		}
	}()
	c, _ := net.Dial("tcp", ln.Addr().String())
	defer c.Close()
	_ = c.SetReadDeadline(time.Now().Add(time.Second))
	if _, err := c.Read(make([]byte, 1)); err == nil {
		t.Error("disallowed connection was not closed")
	}
	select {
	case <-got:
		t.Error("disallowed connection accepted")
	default:
	}
}
