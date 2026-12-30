// SPDX-License-Identifier: MIT

package manifest

import (
	"crypto/ed25519"
	"crypto/subtle"
	"encoding/binary"
	"encoding/hex"
	"regexp"
	"slices"
	"strconv"
	"strings"
)

// magic opens every canonical manifest, so a signature made here can never
// be mistaken for a signature over some other kind of document.
const magic = "rio-release-manifest-v1\x00"

// number is one part of a version: no leading zeros, so one version has one
// spelling (and one directory on the hub), and at most 18 digits, so it fits
// a uint64 with room to spare for a unix timestamp.
const number = `(0|[1-9][0-9]{0,17})`

var (
	namePattern    = regexp.MustCompile(`^[a-z0-9][a-z0-9-]{0,63}$`)
	versionPattern = regexp.MustCompile(`^` + number + `\.` + number + `\.` + number + `$`)
	targetPattern  = regexp.MustCompile(`^[a-z0-9][a-z0-9_]{0,31}$`)
	digestPattern  = regexp.MustCompile(`^[0-9a-f]{64}$`)
)

// ValidName reports whether name is a program name: it is used as a file
// name on the hub and on the board, so the grammar admits no separator, no
// dot and no upper case.
func ValidName(name string) bool { return namePattern.MatchString(name) }

// ValidVersion reports whether version is MAJOR.MINOR.BUILD in digits.
func ValidVersion(version string) bool { return versionPattern.MatchString(version) }

// ValidTarget reports whether target names a machine architecture ("riscv64").
func ValidTarget(target string) bool { return targetPattern.MatchString(target) }

// ValidDigest reports whether digest is a SHA-256 in lower-case hex.
func ValidDigest(digest string) bool { return digestPattern.MatchString(digest) }

// Validate refuses a manifest any of whose fields is outside its grammar,
// naming the first such field.
func Validate(m Manifest) error {
	switch {
	case !ValidName(m.Name):
		return ErrName
	case !ValidVersion(m.Version):
		return ErrVersion
	case !ValidTarget(m.Target):
		return ErrTarget
	case !ValidDigest(m.SHA256):
		return ErrDigest
	case m.Size < 0:
		return ErrSize
	}
	return nil
}

// Canonical is the byte string that is signed: the magic, then each text
// field as a 4-byte big-endian length followed by its bytes, then the size
// as 8 bytes. Lengths make the encoding unambiguous: no two different
// manifests share it, whatever their fields contain.
func Canonical(m Manifest) []byte {
	out := []byte(magic)
	for _, field := range []string{m.Name, m.Version, m.Target, m.SHA256} {
		out = binary.BigEndian.AppendUint32(out, uint32(len(field))) // #nosec G115 -- a field is at most 64 bytes once validated
		out = append(out, field...)
	}
	return binary.BigEndian.AppendUint64(out, uint64(m.Size)) // #nosec G115 -- the bit pattern is what is signed
}

// Sign is the publisher's detached signature over m's canonical bytes.
func Sign(private ed25519.PrivateKey, m Manifest) []byte {
	return ed25519.Sign(private, Canonical(m))
}

// Verify reports whether signature is public's signature over m. A key or a
// signature of the wrong length is a plain "no", never a panic.
func Verify(public ed25519.PublicKey, m Manifest, signature []byte) bool {
	if len(public) != ed25519.PublicKeySize || len(signature) != ed25519.SignatureSize {
		return false
	}
	return ed25519.Verify(public, Canonical(m), signature)
}

// Compare orders two versions numerically, part by part: -1 when a is older
// than b, 0 when they are the same, 1 when a is newer.
func Compare(a, b string) (int, error) {
	left, err := parts(a)
	if err != nil {
		return 0, err
	}
	right, err := parts(b)
	if err != nil {
		return 0, err
	}
	return slices.Compare(left, right), nil
}

// parts is a version's three numbers.
func parts(version string) ([]uint64, error) {
	if !ValidVersion(version) {
		return nil, ErrVersion
	}
	numbers := make([]uint64, 0, 3)
	for _, text := range strings.Split(version, ".") {
		n, err := strconv.ParseUint(text, 10, 64)
		if err != nil {
			return nil, ErrVersion
		}
		numbers = append(numbers, n)
	}
	return numbers, nil
}

// CheckPayload compares what was actually received, n bytes whose SHA-256 is
// sum, with what m promises. Both the hub and the board call it on the bytes
// they counted and hashed themselves, never on a figure somebody sent.
func CheckPayload(m Manifest, n int64, sum []byte) error {
	if n != m.Size {
		return ErrSizeMismatch
	}
	if subtle.ConstantTimeCompare([]byte(hex.EncodeToString(sum)), []byte(m.SHA256)) != 1 {
		return ErrDigestMismatch
	}
	return nil
}
