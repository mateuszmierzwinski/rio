package tftp

import (
	"net/netip"
	"sync"
	"testing"
)

func TestLimiterCaps(t *testing.T) {
	l := newLimiter(3, 2)
	a, b := netip.MustParseAddr("10.0.0.1"), netip.MustParseAddr("10.0.0.2")
	first, second, third := l.admit(a), l.admit(a), l.admit(a)
	if !first || !second || third {
		t.Fatal("per-IP cap of 2")
	}
	if !l.admit(b) || l.admit(b) {
		t.Fatal("total cap of 3")
	}
	l.release(a)
	if !l.admit(b) {
		t.Fatal("released slot not reusable")
	}
}

func TestLimiterReleaseUnknownIsHarmless(t *testing.T) {
	l := newLimiter(1, 1).(*limiter)
	l.release(netip.MustParseAddr("10.0.0.9"))
	if l.total != 0 || len(l.perIP) != 0 {
		t.Fatal("release of nothing changed counts")
	}
	ip := netip.MustParseAddr("10.0.0.1")
	l.admit(ip)
	l.release(ip)
	if len(l.perIP) != 0 {
		t.Fatal("idle IP kept")
	}
}

func TestLimiterConcurrent(t *testing.T) {
	l := newLimiter(1000, 1000).(*limiter)
	ip := netip.MustParseAddr("10.0.0.1")
	var wg sync.WaitGroup
	for range 100 {
		wg.Go(func() {
			if l.admit(ip) {
				l.release(ip)
			}
		})
	}
	wg.Wait()
	if l.total != 0 {
		t.Fatalf("total %d", l.total)
	}
}

func BenchmarkLimiter(b *testing.B) {
	l := newLimiter(64, 8)
	ip := netip.MustParseAddr("10.0.0.1")
	for b.Loop() {
		l.admit(ip)
		l.release(ip)
	}
}
