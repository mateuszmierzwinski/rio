package ftp

import (
	"sync"
	"testing"
)

func TestConnLimiter(t *testing.T) {
	l := newConnLimiter(3, 2)
	first, second, third := l.acquire("a"), l.acquire("a"), l.acquire("a")
	if !first || !second || third {
		t.Fatal("per-address cap")
	}
	if !l.acquire("b") || l.acquire("c") {
		t.Fatal("total cap")
	}
	l.release("a")
	if !l.acquire("c") {
		t.Fatal("released slot not reusable")
	}
	l.release("a")
	l.release("b")
	l.release("c")
	if l.total != 0 || len(l.perIP) != 0 {
		t.Errorf("limiter not empty: %d %v", l.total, l.perIP)
	}
}

func TestConnLimiterConcurrent(t *testing.T) {
	l := newConnLimiter(1000, 1000)
	var wg sync.WaitGroup
	for range 50 {
		wg.Go(func() {
			for range 100 {
				if l.acquire("x") {
					l.release("x")
				}
			}
		})
	}
	wg.Wait()
	if l.total != 0 {
		t.Errorf("total = %d", l.total)
	}
}
