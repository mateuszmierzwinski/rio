package sessions

import (
	"strconv"
	"strings"
	"sync"
	"testing"
	"time"
)

type fakeClock struct {
	mu  sync.Mutex
	now time.Time
}

func (c *fakeClock) Now() time.Time {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.now
}

func (c *fakeClock) advance(d time.Duration) {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.now = c.now.Add(d)
}

func newStore() (Store, *fakeClock) {
	c := &fakeClock{now: time.Unix(1_800_000_000, 0)}
	return New(c, DefaultPolicy()), c
}

func TestCreateLookupDelete(t *testing.T) {
	s, _ := newStore()
	tok, err := s.Create("bob")
	if err != nil || len(tok) != 43 {
		t.Fatalf("%q %v", tok, err)
	}
	if u, ok := s.Lookup(tok); !ok || u != "bob" {
		t.Fatal("lookup")
	}
	s.Delete(tok)
	if _, ok := s.Lookup(tok); ok {
		t.Fatal("deleted session alive")
	}
}

func TestForgedTokensRefused(t *testing.T) {
	s, _ := newStore()
	tok, _ := s.Create("bob")
	for _, f := range []string{"", "x", strings.Repeat("A", 43), tok[:42] + "!", tok + "A"} {
		if _, ok := s.Lookup(f); ok {
			t.Errorf("forged %q accepted", f)
		}
	}
}

func TestIdleAndAbsoluteExpiry(t *testing.T) {
	s, c := newStore()
	tok, _ := s.Create("bob")
	c.advance(29 * time.Minute)
	if _, ok := s.Lookup(tok); !ok {
		t.Fatal("expired too early")
	}
	c.advance(31 * time.Minute)
	if _, ok := s.Lookup(tok); ok {
		t.Fatal("idle session alive")
	}
	tok, _ = s.Create("bob")
	for range 25 {
		c.advance(29 * time.Minute)
		_, _ = s.Lookup(tok)
	}
	if _, ok := s.Lookup(tok); ok {
		t.Fatal("session outlived the absolute limit")
	}
}

func TestDeleteUserAndBounds(t *testing.T) {
	s, _ := newStore()
	var toks []string
	for range 20 {
		tok, _ := s.Create("bob")
		toks = append(toks, tok)
	}
	if _, ok := s.Lookup(toks[0]); ok {
		t.Fatal("per-user bound not applied")
	}
	if _, ok := s.Lookup(toks[19]); !ok {
		t.Fatal("newest evicted")
	}
	other, _ := s.Create("amy")
	s.DeleteUser("bob")
	if _, ok := s.Lookup(toks[19]); ok {
		t.Fatal("DeleteUser")
	}
	if _, ok := s.Lookup(other); !ok {
		t.Fatal("DeleteUser removed another user")
	}
	m := New(&fakeClock{now: time.Unix(0, 0)}, Policy{Idle: time.Hour, Absolute: time.Hour, MaxTotal: 5, MaxPerUser: 5}).(*memory)
	for i := range 50 {
		_, _ = m.Create("u" + strconv.Itoa(i))
	}
	if len(m.byKey) > 5 {
		t.Fatal("total bound")
	}
}

func TestConcurrent(t *testing.T) {
	s, _ := newStore()
	var wg sync.WaitGroup
	for i := range 32 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			tok, _ := s.Create("u" + strconv.Itoa(i%4))
			_, _ = s.Lookup(tok)
			s.DeleteUser("u0")
			s.Delete(tok)
		}()
	}
	wg.Wait()
}

func TestTokenShape(t *testing.T) {
	if !TokenShapeOK(strings.Repeat("a", 43)) || TokenShapeOK(strings.Repeat("a", 44)) || TokenShapeOK(strings.Repeat("+", 43)) {
		t.Fatal("TokenShapeOK")
	}
}

func BenchmarkTokenShapeOK(b *testing.B) {
	t := strings.Repeat("aZ0-_", 8) + "abc"
	for b.Loop() {
		_ = TokenShapeOK(t)
	}
}

func BenchmarkDigest(b *testing.B) {
	for b.Loop() {
		_ = digest("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQ")
	}
}
