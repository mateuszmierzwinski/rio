package authn

import (
	"context"
	"errors"
	"strconv"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// fakeClock is a settable clock.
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

// countingHasher matches "h:"+password and counts compares.
type countingHasher struct{ calls atomic.Int64 }

func (h *countingHasher) Compare(hash, p string) error {
	h.calls.Add(1)
	if hash != "h:"+p {
		return errors.New("mismatch")
	}
	return nil
}

// fakeCreds is a fixed user table.
type fakeCreds struct {
	mu     sync.Mutex
	hashes map[string]string
	keys   map[string]string // access key -> user
}

func (f *fakeCreds) PasswordHash(name string) (string, bool, bool) {
	f.mu.Lock()
	defer f.mu.Unlock()
	h, ok := f.hashes[name]
	return h, name == "admin", ok
}

func (f *fakeCreds) S3Secret(key string) (string, bool, []byte, bool) {
	u, ok := f.keys[key]
	if !ok {
		return "", false, nil, false
	}
	return u, false, []byte("secret-of-" + u), true
}

func (f *fakeCreds) setHash(name, h string) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.hashes[name] = h
}

func newAuth(t *testing.T) (auth.Authenticator, *fakeClock, *countingHasher, *fakeCreds) {
	t.Helper()
	clock := &fakeClock{now: time.Unix(1_800_000_000, 0)}
	h := &countingHasher{}
	creds := &fakeCreds{hashes: map[string]string{"bob": "h:pw-bob", "admin": "h:pw-admin"}, keys: map[string]string{"AKBOB": "bob"}}
	a, err := New(creds, h, clock, DefaultPolicy())
	if err != nil {
		t.Fatal(err)
	}
	return a, clock, h, creds
}

var ctx = context.Background()

func TestPasswordSuccessAndDenied(t *testing.T) {
	a, _, _, _ := newAuth(t)
	p, err := a.Password(ctx, "admin", "pw-admin", "10.0.0.1")
	if err != nil || p.User != "admin" || !p.Admin {
		t.Fatalf("%+v %v", p, err)
	}
	if _, err := a.Password(ctx, "bob", "nope", "10.0.0.1"); !errors.Is(err, auth.ErrDenied) {
		t.Fatalf("wrong password err = %v", err)
	}
	if _, err := a.Password(ctx, "ghost", "x", "10.0.0.1"); !errors.Is(err, auth.ErrDenied) {
		t.Fatalf("unknown user err = %v", err)
	}
}

func TestUnknownUserStillRunsBcrypt(t *testing.T) {
	a, _, h, _ := newAuth(t)
	_, _ = a.Password(ctx, "ghost", "x", "10.0.0.1")
	if h.calls.Load() != 1 {
		t.Fatal("unknown user answered without a hash compare (timing oracle)")
	}
	if len(dummyHash) != 60 {
		t.Fatal("dummy hash is not a bcrypt hash")
	}
}

func TestSuccessIsCachedAndInvalidatedByPasswordChange(t *testing.T) {
	a, clock, h, creds := newAuth(t)
	for range 5 {
		if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.1"); err != nil {
			t.Fatal(err)
		}
	}
	if h.calls.Load() != 1 {
		t.Fatalf("bcrypt ran %d times; want 1", h.calls.Load())
	}
	creds.setHash("bob", "h:new")
	if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.1"); !errors.Is(err, auth.ErrDenied) {
		t.Fatal("old password still accepted from cache after change")
	}
	_, _ = a.Password(ctx, "bob", "new", "10.0.0.1")
	before := h.calls.Load()
	clock.advance(6 * time.Minute)
	_, _ = a.Password(ctx, "bob", "new", "10.0.0.1")
	if h.calls.Load() != before+1 {
		t.Fatal("expired cache entry was used")
	}
}

func TestPairLockoutAfterFive(t *testing.T) {
	a, clock, _, _ := newAuth(t)
	for range 5 {
		_, _ = a.Password(ctx, "bob", "bad", "10.0.0.9")
	}
	if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.9"); !errors.Is(err, auth.ErrLocked) {
		t.Fatalf("err = %v; want locked", err)
	}
	if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.10"); err != nil {
		t.Fatal("another address should not be locked")
	}
	clock.advance(16 * time.Minute)
	if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.9"); err != nil {
		t.Fatalf("lock did not expire: %v", err)
	}
}

func TestAddressLockoutAfterTwenty(t *testing.T) {
	a, _, _, _ := newAuth(t)
	for i := range 20 {
		_, _ = a.Password(ctx, "user"+strconv.Itoa(i), "bad", "10.0.0.7")
	}
	if _, err := a.Password(ctx, "admin", "pw-admin", "10.0.0.7"); !errors.Is(err, auth.ErrLocked) {
		t.Fatalf("err = %v; want locked", err)
	}
}

func TestOldFailuresAgeOut(t *testing.T) {
	a, clock, _, _ := newAuth(t)
	for range 4 {
		_, _ = a.Password(ctx, "bob", "bad", "10.0.0.3")
	}
	clock.advance(16 * time.Minute)
	_, _ = a.Password(ctx, "bob", "bad", "10.0.0.3")
	if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.3"); err != nil {
		t.Fatalf("failures outside the window counted: %v", err)
	}
}

func TestS3KeyAndFailures(t *testing.T) {
	a, _, _, _ := newAuth(t)
	p, sec, err := a.S3Key(ctx, "AKBOB", "10.0.0.4")
	if err != nil || p.User != "bob" || string(sec) != "secret-of-bob" {
		t.Fatalf("%+v %q %v", p, sec, err)
	}
	sec.Zero()
	if _, _, err := a.S3Key(ctx, "NOPE", "10.0.0.4"); !errors.Is(err, auth.ErrDenied) {
		t.Fatal("unknown key")
	}
	for range 5 {
		a.S3Failed(ctx, "AKBOB", "10.0.0.4")
	}
	if _, _, err := a.S3Key(ctx, "AKBOB", "10.0.0.4"); !errors.Is(err, auth.ErrLocked) {
		t.Fatalf("err = %v; want locked", err)
	}
	if _, err := a.Password(ctx, "bob", "pw-bob", "10.0.0.4"); !errors.Is(err, auth.ErrLocked) {
		t.Fatal("S3 failures must lock the same user over every protocol")
	}
}

func TestUnknownS3KeysLockTheAddress(t *testing.T) {
	a, _, _, _ := newAuth(t)
	for i := range 20 {
		a.S3Failed(ctx, "K"+strconv.Itoa(i), "10.0.0.5")
	}
	if _, _, err := a.S3Key(ctx, "AKBOB", "10.0.0.5"); !errors.Is(err, auth.ErrLocked) {
		t.Fatalf("err = %v", err)
	}
}

func TestCancelledContext(t *testing.T) {
	a, _, _, _ := newAuth(t)
	c, cancel := context.WithCancel(ctx)
	cancel()
	if _, err := a.Password(c, "bob", "pw-bob", "x"); err == nil {
		t.Fatal("cancelled")
	}
	if _, _, err := a.S3Key(c, "AKBOB", "x"); err == nil {
		t.Fatal("cancelled")
	}
}

func TestTablesStayBounded(t *testing.T) {
	p := DefaultPolicy()
	p.MaxTracked = 50
	l := newLockout(p)
	now := time.Unix(0, 0)
	for range 5 {
		l.fail("victim", "bob", now)
	}
	for i := range 500 {
		l.fail("10.1."+strconv.Itoa(i), "x", now)
	}
	if len(l.counts) > 60 {
		t.Fatalf("lockout table grew to %d", len(l.counts))
	}
	if !l.locked("victim", "bob", now) {
		t.Fatal("flooding the table dropped a lock")
	}
	c := newSuccessCache(3)
	for i := range 10 {
		c.store([32]byte{byte(i)}, cached{expires: now.Add(time.Hour)}, now)
	}
	if len(c.entries) > 3 {
		t.Fatal("cache grew")
	}
}

func TestConcurrentSignIns(t *testing.T) {
	a, _, _, _ := newAuth(t)
	var wg sync.WaitGroup
	for i := range 64 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			from := "10.2.0." + strconv.Itoa(i%8)
			_, _ = a.Password(ctx, "bob", "pw-bob", from)
			_, _ = a.Password(ctx, "bob", "bad", from)
			_, sec, _ := a.S3Key(ctx, "AKBOB", from)
			sec.Zero()
			a.S3Failed(ctx, "nope", from)
		}()
	}
	wg.Wait()
}

func BenchmarkPairKey(b *testing.B) {
	for b.Loop() {
		_ = pairKey("192.168.1.20", "bob")
	}
}

func BenchmarkAddressKey(b *testing.B) {
	for b.Loop() {
		_ = addressKey("192.168.1.20")
	}
}

func BenchmarkS3Subject(b *testing.B) {
	for b.Loop() {
		_ = s3Subject("AKIAIOSFODNN7EXAMPLE")
	}
}

func BenchmarkSystemClock(b *testing.B) {
	c := SystemClock()
	for b.Loop() {
		_ = c.Now()
	}
}

func BenchmarkCachedPassword(b *testing.B) {
	clock := &fakeClock{now: time.Unix(1_800_000_000, 0)}
	creds := &fakeCreds{hashes: map[string]string{"bob": "h:pw"}}
	a, _ := New(creds, &countingHasher{}, clock, DefaultPolicy())
	for b.Loop() {
		_, _ = a.Password(ctx, "bob", "pw", "10.0.0.1")
	}
}

func TestUnknownS3KeyLookupsCountByThemselves(t *testing.T) {
	a, _, _, _ := newAuth(t)
	for i := range 20 {
		if _, _, err := a.S3Key(ctx, "UNKNOWN"+strconv.Itoa(i), "10.0.0.6"); !errors.Is(err, auth.ErrDenied) {
			t.Fatalf("lookup %d: %v", i, err)
		}
	}
	if _, _, err := a.S3Key(ctx, "AKBOB", "10.0.0.6"); !errors.Is(err, auth.ErrLocked) {
		t.Fatalf("unknown keys alone must lock the address: %v", err)
	}
	for range 5 {
		_, _, _ = a.S3Key(ctx, "SAMEKEY", "10.0.0.8")
	}
	if _, _, err := a.S3Key(ctx, "SAMEKEY", "10.0.0.8"); !errors.Is(err, auth.ErrLocked) {
		t.Fatalf("one unknown key guessed 5 times: %v", err)
	}
}
