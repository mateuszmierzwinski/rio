package main

import (
	"crypto"
	"crypto/rand"
	"crypto/rsa"
	"crypto/x509"
	"encoding/pem"
	"os"
	"path/filepath"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adb"
)

// keyFile is a Signer whose key lives in a file (PKCS#8, PEM, as adb keeps
// its own): read for each use, made the first time.
type keyFile struct {
	path string
	name string // the key's name on the device's list: user@host
}

// newKeyFile gives the signer for the key at path.
func newKeyFile(path, name string) adb.Signer {
	return &keyFile{path: path, name: name}
}

// load reads the key, making and storing one when the file is not there.
func (k *keyFile) load() (*rsa.PrivateKey, error) {
	raw, err := os.ReadFile(k.path)
	if os.IsNotExist(err) {
		return k.make()
	}
	if err != nil {
		return nil, err
	}
	block, _ := pem.Decode(raw)
	if block == nil {
		return nil, adb.ErrKey
	}
	parsed, err := x509.ParsePKCS8PrivateKey(block.Bytes)
	if err != nil {
		return nil, adb.ErrKey
	}
	key, isRSA := parsed.(*rsa.PrivateKey)
	if !isRSA {
		return nil, adb.ErrKey
	}
	return key, nil
}

// make generates a key and writes it where only its owner reads it.
func (k *keyFile) make() (*rsa.PrivateKey, error) {
	key, err := rsa.GenerateKey(rand.Reader, adb.KeyBits)
	if err != nil {
		return nil, err
	}
	der, err := x509.MarshalPKCS8PrivateKey(key)
	if err != nil {
		return nil, err
	}
	if err := os.MkdirAll(filepath.Dir(k.path), 0o700); err != nil {
		return nil, err
	}
	text := pem.EncodeToMemory(&pem.Block{Type: "PRIVATE KEY", Bytes: der})
	return key, os.WriteFile(k.path, text, 0o600)
}

// Sign signs the token as a SHA-1 digest, which is what a device checks.
func (k *keyFile) Sign(token []byte) ([]byte, error) {
	key, err := k.load()
	if err != nil {
		return nil, err
	}
	return rsa.SignPKCS1v15(nil, key, crypto.SHA1, token)
}

// PublicKey gives the key as a device stores it.
func (k *keyFile) PublicKey() ([]byte, error) {
	key, err := k.load()
	if err != nil {
		return nil, err
	}
	return adb.EncodePublicKey(&key.PublicKey, k.name)
}
