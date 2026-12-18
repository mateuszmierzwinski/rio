package accounts

import (
	"crypto/rand"
	"math/big"
)

// Lengths of the S3 key pair and the bounds of a name and a password.
const (
	accessKeyLen   = 20
	secretLen      = 40
	maxNameLen     = 32
	minPasswordLen = 8
	maxPasswordLen = 72 // bcrypt's input limit
)

// The alphabets the S3 key pair is drawn from.
const (
	accessKeyAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
	secretAlphabet    = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
)

// ValidName reports whether name matches ^[a-z][a-z0-9_.-]{0,31}$.
func ValidName(name string) bool {
	if name == "" || len(name) > maxNameLen || name[0] < 'a' || name[0] > 'z' {
		return false
	}
	for i := 1; i < len(name); i++ {
		if !nameByte(name[i]) {
			return false
		}
	}
	return true
}

// nameByte reports whether c may follow the first character of a name.
func nameByte(c byte) bool {
	return c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_' || c == '.' || c == '-'
}

// ValidPassword reports whether a password's length is acceptable.
func ValidPassword(p string) bool {
	return len(p) >= minPasswordLen && len(p) <= maxPasswordLen
}

// RandomString is n characters drawn uniformly from alphabet with
// crypto/rand (rand.Int rejects rather than biases).
func RandomString(alphabet string, n int) (string, error) {
	out := make([]byte, n)
	limit := big.NewInt(int64(len(alphabet)))
	for i := range out {
		v, err := rand.Int(rand.Reader, limit)
		if err != nil {
			return "", ErrRandom
		}
		out[i] = alphabet[v.Int64()]
	}
	return string(out), nil
}
