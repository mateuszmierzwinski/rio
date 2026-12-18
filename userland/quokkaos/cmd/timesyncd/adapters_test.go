package main

import (
	"context"
	"errors"
	"flag"
	"net"
	"os"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/sntp"
)

// fakeServer answers one SNTP request on 127.0.0.1 with a server packet
// echoing the request's transmit time, as a real server does.
func fakeServer(t *testing.T, answer bool) string {
	t.Helper()
	pc, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = pc.Close() })
	go func() {
		buf := make([]byte, 512)
		n, from, err := pc.ReadFrom(buf)
		if err != nil || !answer || n < sntp.PacketSize {
			return
		}
		reply := make([]byte, sntp.PacketSize)
		reply[0] = 4<<3 | 4
		reply[1] = 1
		copy(reply[24:32], buf[40:48])
		now := sntp.Request(time.Date(2026, 11, 3, 12, 0, 0, 0, time.UTC))
		copy(reply[32:40], now[40:48])
		copy(reply[40:48], now[40:48])
		_, _ = pc.WriteTo(reply, from)
	}()
	return pc.LocalAddr().String()
}

func TestUDPExchangerGetsAnAnswer(t *testing.T) {
	addr := fakeServer(t, true)
	reply, sent, received, err := udpExchanger{timeout: 2 * time.Second}.Exchange(context.Background(), addr, sntp.Request)
	if err != nil {
		t.Fatal(err)
	}
	a, err := sntp.Parse(reply, sent, received)
	if err != nil || a.Now.Year() != 2026 || a.Stratum != 1 {
		t.Fatalf("%+v %v", a, err)
	}
}

func TestUDPExchangerTimesOut(t *testing.T) {
	addr := fakeServer(t, false)
	_, _, _, err := udpExchanger{timeout: 200 * time.Millisecond}.Exchange(context.Background(), addr, sntp.Request)
	var ne net.Error
	if !errors.As(err, &ne) || !ne.Timeout() {
		t.Fatalf("want a timeout, got %v", err)
	}
}

func TestUDPExchangerRefusesABadAddress(t *testing.T) {
	if _, _, _, err := (udpExchanger{timeout: time.Second}).Exchange(context.Background(), "no-port", sntp.Request); err == nil {
		t.Fatal("dialled an address with no port")
	}
}

func TestSystemClock(t *testing.T) {
	c := systemClock{}
	if d := time.Since(c.Now()); d < 0 || d > time.Second {
		t.Fatalf("Now is %v away", d)
	}
	if os.Geteuid() != 0 {
		if err := c.Set(time.Now()); err == nil {
			t.Fatal("an unprivileged process set the clock")
		}
	}
}

func TestServerList(t *testing.T) {
	got, err := serverList(" a:123, ,b:123 ")
	if err != nil || len(got) != 2 || got[0] != "a:123" || got[1] != "b:123" {
		t.Fatalf("%v %v", got, err)
	}
	if _, err := serverList(" , "); !errors.Is(err, errNoServers) {
		t.Fatalf("empty: %v", err)
	}
	if _, err := serverList("noport"); err == nil {
		t.Fatal("a server without a port was accepted")
	}
}

func TestNewSyncerAndUsage(t *testing.T) {
	s := newSystemSyncer([]string{"a:123"}, time.Second, "")
	if len(s.servers) != 1 || s.net == nil || s.clock == nil || s.log == nil {
		t.Fatalf("%+v", s)
	}
	old := os.Stderr
	r, w, _ := os.Pipe()
	os.Stderr = w
	flag.Usage()
	_ = w.Close()
	os.Stderr = old
	b := make([]byte, 4096)
	n, _ := r.Read(b)
	if !strings.Contains(string(b[:n]), "Sets the wall clock") {
		t.Fatalf("usage: %q", b[:n])
	}
}
