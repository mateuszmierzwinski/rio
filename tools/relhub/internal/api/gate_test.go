// SPDX-License-Identifier: MIT

package api

import (
	"errors"
	"fmt"
	"strings"
	"testing"
)

func TestTokenGate(t *testing.T) {
	gate, err := NewTokenGate([]byte(goodToken))
	if err != nil || !gate.Enabled() || !gate.Allows(goodToken) {
		t.Fatalf("the right token was refused: %v", err)
	}
	for _, wrong := range []string{"", "x", goodToken + " ", strings.ToUpper(goodToken)} {
		if gate.Allows(wrong) {
			t.Errorf("%q was allowed", wrong)
		}
	}
}

func TestTokenGateWithoutATokenAllowsNobody(t *testing.T) {
	gate, err := NewTokenGate(nil)
	if err != nil || gate.Enabled() || gate.Allows("") || gate.Allows(goodToken) {
		t.Fatalf("a hub without a token lets somebody publish: %v", err)
	}
}

func TestTokenGateRefusesAWeakToken(t *testing.T) {
	if _, err := NewTokenGate([]byte("short")); !errors.Is(err, ErrWeakToken) {
		t.Fatalf("got %v", err)
	}
}

// What the hub keeps for its lifetime is not the token.
func TestTokenGateDoesNotKeepTheToken(t *testing.T) {
	gate, _ := NewTokenGate([]byte(goodToken))
	if kept := fmt.Sprintf("%+v %s", gate, gate); strings.Contains(kept, goodToken) {
		t.Fatal("the gate holds the token itself")
	}
}

func BenchmarkTokenGateAllows(b *testing.B) {
	gate, _ := NewTokenGate([]byte(goodToken))
	for b.Loop() {
		gate.Allows(goodToken)
	}
}
