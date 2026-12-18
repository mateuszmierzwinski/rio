package auth

import "testing"

func TestSecretZero(t *testing.T) {
	s := Secret("hunter2")
	s.Zero()
	for _, b := range s {
		if b != 0 {
			t.Fatal("secret not zeroed")
		}
	}
	Secret(nil).Zero() // must not panic
}
