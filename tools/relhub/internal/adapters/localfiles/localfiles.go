// SPDX-License-Identifier: MIT

// Package localfiles is the publisher's disk.
package localfiles

import (
	"errors"
	"io"
	"io/fs"
	"os"
	"path/filepath"

	"mattmierzwinski.com/rio/tools/relhub/internal/publisher"
)

const (
	maxSecret     = 4096
	privateSuffix = ".key"
	publicSuffix  = ".pub"
)

// secrets reads secret files.
type secrets struct{}

// Secrets reads a private key or a token from a file only its owner can read.
func Secrets() publisher.Secrets { return secrets{} }

// Read implements publisher.Secrets.
func (secrets) Read(path string) ([]byte, error) {
	file, err := os.Open(path) // #nosec G304 -- the operator's own key or token file, named on the command line
	if err != nil {
		return nil, err
	}
	defer func() { _ = file.Close() }()
	info, err := file.Stat()
	if err != nil {
		return nil, err
	}
	if info.Mode().Perm()&0o077 != 0 {
		return nil, ErrSecretMode
	}
	if info.Size() > maxSecret {
		return nil, ErrSecretSize
	}
	return io.ReadAll(io.LimitReader(file, maxSecret))
}

// keyWriter writes new key pairs.
type keyWriter struct{}

// KeyWriter writes a key pair as <id>.key (mode 0600) and <id>.pub.
func KeyWriter() publisher.KeyWriter { return keyWriter{} }

// Write implements publisher.KeyWriter. Both files are created exclusively:
// an existing key is never replaced.
func (keyWriter) Write(dir, id string, private, public []byte) (publisher.KeyPair, error) {
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return publisher.KeyPair{}, err
	}
	pair := publisher.KeyPair{ID: id, PrivatePath: filepath.Join(dir, id+privateSuffix), PublicPath: filepath.Join(dir, id+publicSuffix)}
	if err := createExclusive(pair.PrivatePath, private, 0o600); err != nil {
		return publisher.KeyPair{}, err
	}
	if err := createExclusive(pair.PublicPath, public, 0o644); err != nil {
		return publisher.KeyPair{}, err
	}
	return pair, nil
}

// createExclusive writes a new file and refuses an existing one. A key file
// that could not be closed was not written: the close's error is returned.
func createExclusive(path string, content []byte, mode fs.FileMode) (err error) {
	file, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, mode) // #nosec G304 -- a path built here from the output directory and a hex id
	if errors.Is(err, fs.ErrExist) {
		return ErrKeyExists
	}
	if err != nil {
		return err
	}
	defer func() { err = errors.Join(err, file.Close()) }()
	if _, err := file.Write(content); err != nil {
		return err
	}
	return file.Sync()
}

// artifacts opens artifacts.
type artifacts struct{}

// Artifacts opens the file to be released.
func Artifacts() publisher.Artifacts { return artifacts{} }

// Open implements publisher.Artifacts.
func (artifacts) Open(path string) (io.ReadSeekCloser, error) {
	return os.Open(path) // #nosec G304 -- the artifact the publisher named
}
