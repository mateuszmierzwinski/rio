package ftp

import (
	"bufio"
	"context"
	"errors"
	"net"
	"strings"
	"testing"
	"time"
)

func TestServeStopsAndClosesSessions(t *testing.T) {
	e := newTestEnv(t)
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- New(fastConfig(), Deps{Directory: e.dir, Auth: e.auth}).Serve(ctx, ln) }()
	c := dial(t, ln.Addr().String())
	c.login("alice", "wonderland")
	_ = c.epsv()
	cancel()
	select {
	case err := <-done:
		if err != nil {
			t.Errorf("Serve = %v", err)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("Serve did not return")
	}
	if !c.closedByServer() {
		t.Error("session survived Serve")
	}
	if _, err := net.Dial("tcp", ln.Addr().String()); err == nil {
		t.Error("listener still open")
	}
}

func TestServeReturnsListenerError(t *testing.T) {
	e := newTestEnv(t)
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	_ = ln.Close()
	err = New(fastConfig(), Deps{Directory: e.dir, Auth: e.auth}).Serve(context.Background(), ln)
	if !errors.Is(err, net.ErrClosed) {
		t.Errorf("Serve on a closed listener = %v", err)
	}
}

func TestNewWarnsOnBadPublicHost(t *testing.T) {
	s := New(Config{PublicHost: "nas.local"}, Deps{}).(*server)
	if s.publicIP != nil || s.log == nil {
		t.Error("a host name was taken as the public address")
	}
}

func TestConnectionCaps(t *testing.T) {
	cfg := fastConfig()
	cfg.MaxConns, cfg.MaxConnsPerIP = 3, 2
	e := startServer(t, cfg)
	dial(t, e.addr)
	dial(t, e.addr)
	raw, err := net.Dial("tcp", e.addr)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = raw.Close() }()
	_ = raw.SetReadDeadline(time.Now().Add(5 * time.Second))
	line, _ := bufio.NewReader(raw).ReadString('\n')
	if !strings.HasPrefix(line, "421 ") {
		t.Errorf("third connection from one address got %q", line)
	}
}

func TestSlotReleasedOnQuit(t *testing.T) {
	cfg := fastConfig()
	cfg.MaxConnsPerIP = 1
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	c.expect(221, "QUIT")
	c.closedByServer()
	deadline := time.Now().Add(5 * time.Second)
	for time.Now().Before(deadline) {
		raw, err := net.Dial("tcp", e.addr)
		if err != nil {
			t.Fatal(err)
		}
		line, _ := bufio.NewReader(raw).ReadString('\n')
		_ = raw.Close()
		if strings.HasPrefix(line, "220 ") {
			return
		}
		time.Sleep(20 * time.Millisecond)
	}
	t.Error("the slot was never released")
}
