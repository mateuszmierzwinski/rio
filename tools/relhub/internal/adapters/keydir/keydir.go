// SPDX-License-Identifier: MIT

// Package keydir reads a machine's trusted publisher keys from a directory.
package keydir

import (
	"crypto/ed25519"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// suffix marks a public key file; everything else in the directory is ignored.
const suffix = ".pub"

// maxKeyFile bounds one key file: a key is 45 bytes, a comment a few more.
const maxKeyFile = 4096

// Load reads every regular *.pub file in dir into a ring. The file's name is
// only a label: a key's id is computed from the key.
func Load(dir string) (trust.Ring, error) {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	var publics []ed25519.PublicKey
	for _, entry := range entries {
		if !entry.Type().IsRegular() || !strings.HasSuffix(entry.Name(), suffix) {
			continue
		}
		public, err := readKey(filepath.Join(dir, entry.Name()))
		if err != nil {
			return nil, err
		}
		publics = append(publics, public)
	}
	return trust.NewRing(publics...), nil
}

// readKey reads one public key file, bounded.
func readKey(path string) (ed25519.PublicKey, error) {
	file, err := os.Open(path) // #nosec G304 -- a name the directory listing gave, under the operator's key directory
	if err != nil {
		return nil, err
	}
	defer func() { _ = file.Close() }()
	text, err := io.ReadAll(io.LimitReader(file, maxKeyFile))
	if err != nil {
		return nil, err
	}
	public, err := keys.ParsePublic(text)
	if err != nil {
		return nil, fmt.Errorf("%w: %s", ErrKeyFile, filepath.Base(path))
	}
	return public, nil
}
