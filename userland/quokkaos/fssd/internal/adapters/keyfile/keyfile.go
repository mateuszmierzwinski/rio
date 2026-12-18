// Package keyfile is the key that seals the S3 secrets: 32 random bytes,
// hex-encoded, in a 0600 file in the state directory, made the first time
// fssd starts. Losing it loses every S3 secret (they are rotated from the
// panel); it never leaves the machine.
package keyfile

import (
	"encoding/hex"
	"errors"
	"io/fs"
	"os"
	"strings"

	"mattmierzwinski.com/rio/lib/go/sealed"
)

// fileMode is the key file's mode: the service's user only.
const fileMode = 0o600

// LoadOrCreate is the key in path, made first when there is none. A file
// readable by others is tightened to 0600 rather than refused, so an
// operator's careless copy does not stop the service.
func LoadOrCreate(path string) ([]byte, error) {
	raw, err := os.ReadFile(path) // #nosec G304 -- the key file is seal.key in the operator's -state directory, not request input
	if errors.Is(err, fs.ErrNotExist) {
		return create(path)
	}
	if err != nil {
		return nil, ErrKey
	}
	if err := os.Chmod(path, fileMode); err != nil {
		return nil, ErrKey
	}
	return parse(string(raw))
}

// create writes a fresh key with O_EXCL, so two starts cannot both win.
func create(path string) ([]byte, error) {
	encoded, err := sealed.NewKey()
	if err != nil {
		return nil, ErrKey
	}
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, fileMode) // #nosec G304 -- the key file is seal.key in the operator's -state directory, not request input
	if err != nil {
		return nil, ErrKey
	}
	_, werr := f.WriteString(encoded + "\n")
	serr := f.Sync()
	cerr := f.Close()
	if werr != nil || serr != nil || cerr != nil {
		return nil, ErrKey
	}
	return parse(encoded)
}

// parse decodes the hex key and checks its length.
func parse(s string) ([]byte, error) {
	key, err := hex.DecodeString(strings.TrimSpace(s))
	if err != nil || len(key) != sealed.KeyBytes {
		return nil, ErrKey
	}
	return key, nil
}
