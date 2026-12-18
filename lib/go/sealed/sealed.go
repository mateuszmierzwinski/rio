// Package sealed is authenticated encryption of secrets at rest: AES-256-GCM
// with a random nonce per value and optional associated data. The token is
// base64(nonce||ciphertext||tag); GCM's tag makes any tamper fail, and binding
// associated data (a secret's name) makes a ciphertext copied into another
// row fail too. The key comes from the deployment environment, never the
// repository. Stdlib only.
package sealed

import (
	"crypto/aes"
	"crypto/cipher"
	"crypto/rand"
	"encoding/base64"
	"encoding/hex"
	"io"
)

// KeyBytes is the key length (AES-256).
const KeyBytes = 32

type box struct {
	gcm cipher.AEAD
}

// New makes a Box from a 32-byte key.
func New(key []byte) (Box, error) {
	if len(key) != KeyBytes {
		return nil, ErrKeyLength
	}
	block, err := aes.NewCipher(key)
	if err != nil {
		return nil, err
	}
	gcm, err := cipher.NewGCM(block)
	if err != nil {
		return nil, err
	}
	return &box{gcm: gcm}, nil
}

// KeyFromEnv parses a hex- or base64-encoded 32-byte key. An empty string
// answers (nil, nil), so a caller can run without a vault when none is set.
func KeyFromEnv(s string) ([]byte, error) {
	if s == "" {
		return nil, nil
	}
	if b, err := hex.DecodeString(s); err == nil && len(b) == KeyBytes {
		return b, nil
	}
	b, err := base64.StdEncoding.DecodeString(s)
	if err != nil || len(b) != KeyBytes {
		return nil, ErrKeyLength
	}
	return b, nil
}

// NewKey makes a random key, hex-encoded, for an operator to put in the
// environment.
func NewKey() (string, error) {
	raw := make([]byte, KeyBytes)
	if _, err := io.ReadFull(rand.Reader, raw); err != nil {
		return "", err
	}
	return hex.EncodeToString(raw), nil
}

func (b *box) Seal(plaintext, aad []byte) (string, error) {
	nonce := make([]byte, b.gcm.NonceSize())
	if _, err := io.ReadFull(rand.Reader, nonce); err != nil {
		return "", err
	}
	return base64.StdEncoding.EncodeToString(b.gcm.Seal(nonce, nonce, plaintext, aad)), nil
}

func (b *box) Open(token string, aad []byte) ([]byte, error) {
	raw, err := base64.StdEncoding.DecodeString(token)
	if err != nil {
		return nil, ErrMalformed
	}
	ns := b.gcm.NonceSize()
	if len(raw) < ns {
		return nil, ErrMalformed
	}
	plain, err := b.gcm.Open(nil, raw[:ns], raw[ns:], aad)
	if err != nil {
		return nil, ErrMalformed
	}
	return plain, nil
}

func (b *box) Encrypt(plaintext []byte) (string, error) { return b.Seal(plaintext, nil) }
func (b *box) Decrypt(token string) ([]byte, error)    { return b.Open(token, nil) }
