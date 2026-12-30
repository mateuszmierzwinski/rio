// SPDX-License-Identifier: MIT

// Package keys is how Ed25519 keys and signatures are written down: a key
// file is one line of standard base64 (lines starting with '#' are
// comments), a signature is base64 too, and a key's id is the first 8 bytes
// of the SHA-256 of the public key, in hex.
package keys

import (
	"bytes"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
)

// idBytes is how much of the public key's SHA-256 names it.
const idBytes = 8

// ID is the key id of a public key: what a release says it was signed by,
// and what a key file is found by.
func ID(public ed25519.PublicKey) string {
	sum := sha256.Sum256(public)
	return hex.EncodeToString(sum[:idBytes])
}

// FormatPublic is the content of a public key file.
func FormatPublic(public ed25519.PublicKey) []byte {
	return []byte(base64.StdEncoding.EncodeToString(public) + "\n")
}

// ParsePublic reads a public key file.
func ParsePublic(text []byte) (ed25519.PublicKey, error) {
	raw, err := decodeLine(text, ed25519.PublicKeySize)
	if err != nil {
		return nil, err
	}
	return ed25519.PublicKey(raw), nil
}

// FormatPrivate is the content of a private key file: the 32-byte seed. The
// caller zeroes the result once it is written.
func FormatPrivate(private ed25519.PrivateKey) []byte {
	seed := private.Seed()
	defer Zero(seed)
	out := make([]byte, base64.StdEncoding.EncodedLen(len(seed)), base64.StdEncoding.EncodedLen(len(seed))+1)
	base64.StdEncoding.Encode(out, seed)
	return append(out, '\n')
}

// ParsePrivate reads a private key file. The seed it decoded is zeroed
// before it returns; the caller zeroes the key after signing.
func ParsePrivate(text []byte) (ed25519.PrivateKey, error) {
	seed, err := decodeLine(text, ed25519.SeedSize)
	if err != nil {
		return nil, err
	}
	defer Zero(seed)
	return ed25519.NewKeyFromSeed(seed), nil
}

// Zero overwrites a secret. Best effort: Go may have copied it (Rule 22).
func Zero(secret []byte) { clear(secret) }

// EncodeSignature is a signature as the index and the upload form carry it.
func EncodeSignature(signature []byte) string {
	return base64.StdEncoding.EncodeToString(signature)
}

// DecodeSignature reads a signature back, refusing any that is not 64 bytes.
func DecodeSignature(text string) ([]byte, error) {
	raw, err := base64.StdEncoding.DecodeString(text)
	if err != nil || len(raw) != ed25519.SignatureSize {
		return nil, ErrSignatureFormat
	}
	return raw, nil
}

// decodeLine decodes the first line of a key file that is neither blank nor
// a comment, and insists on its decoded size.
func decodeLine(text []byte, size int) ([]byte, error) {
	for _, line := range bytes.Split(text, []byte("\n")) {
		line = bytes.TrimSpace(line)
		if len(line) == 0 || line[0] == '#' {
			continue
		}
		raw := make([]byte, base64.StdEncoding.DecodedLen(len(line)))
		n, err := base64.StdEncoding.Decode(raw, line)
		if err != nil || n != size {
			Zero(raw)
			return nil, ErrKeyFormat
		}
		return raw[:n], nil
	}
	return nil, ErrKeyFormat
}
