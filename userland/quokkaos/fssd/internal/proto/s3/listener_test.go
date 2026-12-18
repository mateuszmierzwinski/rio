package s3

import (
	"net"
	"testing"
	"time"
)

func TestLimitListener(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	lim := newLimitListener(ln, 2, 1).(*limitListener)
	defer closeQuietly(lim)
	if !lim.admit("a") || lim.admit("a") || !lim.admit("b") || lim.admit("c") {
		t.Fatal("caps not applied")
	}
	lim.leave("a")
	if !lim.admit("c") {
		t.Fatal("freed place not reusable")
	}
	go func() {
		if c, err := net.Dial("tcp", ln.Addr().String()); err == nil {
			time.Sleep(100 * time.Millisecond)
			_ = c.Close()
		}
	}()
	lim.leave("b")
	c, err := lim.Accept()
	if err != nil {
		t.Fatal(err)
	}
	_ = c.Close()
	_ = c.Close()
	if lim.total != 1 {
		t.Fatalf("total after double close %d", lim.total)
	}
}
