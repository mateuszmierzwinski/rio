package auth

// Principal is a signed-in caller.
type Principal struct {
	User  string
	Admin bool
}

// Secret is key material handed out for one use. Zero clears it in place.
type Secret []byte

// Zero overwrites the secret's bytes (best effort: Go does not promise the
// memory is not copied elsewhere — Rule 22).
func (s Secret) Zero() {
	for i := range s {
		s[i] = 0
	}
}
