package passwords

import (
	"errors"
	"strings"
	"testing"
)

func TestHashAndCompare(t *testing.T) {
	h := New()
	hash, err := h.Hash("correct horse")
	if err != nil || !strings.HasPrefix(hash, "$2a$10$") {
		t.Fatalf("hash %q %v", hash, err)
	}
	if h.Compare(hash, "correct horse") != nil {
		t.Fatal("right password refused")
	}
	if !errors.Is(h.Compare(hash, "wrong"), ErrMismatch) || !errors.Is(h.Compare("garbage", "x"), ErrMismatch) {
		t.Fatal("wrong password accepted")
	}
}

func TestTooLongRefused(t *testing.T) {
	if _, err := New().Hash(strings.Repeat("a", 73)); !errors.Is(err, ErrTooLong) {
		t.Fatalf("err = %v", err)
	}
}
