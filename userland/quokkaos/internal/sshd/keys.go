package sshd

import (
	"bytes"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/pem"
	"os"
	"path/filepath"

	"golang.org/x/crypto/ssh"
)

// LoadOrCreateHostKey reads the host key at path, or creates an ed25519 one
// there (0600, its directory 0700) when the file does not exist.
func LoadOrCreateHostKey(path string) (ssh.Signer, error) {
	pemBytes, err := os.ReadFile(path) // #nosec G304 -- the operator's own key path
	if os.IsNotExist(err) {
		pemBytes, err = createHostKey(path)
	}
	if err != nil {
		return nil, err
	}
	return ssh.ParsePrivateKey(pemBytes)
}

// createHostKey writes a new ed25519 key in OpenSSH format and returns it.
func createHostKey(path string) ([]byte, error) {
	_, priv, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		return nil, err
	}
	block, err := ssh.MarshalPrivateKey(priv, "quokkaos host key")
	if err != nil {
		return nil, err
	}
	pemBytes := pem.EncodeToMemory(block)
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return nil, err
	}
	return pemBytes, os.WriteFile(path, pemBytes, 0o600)
}

// AuthorizedKeys reads an authorized_keys file (comments and options ignored).
func AuthorizedKeys(path string) ([]ssh.PublicKey, error) {
	data, err := os.ReadFile(path) // #nosec G304 -- the operator's own key list
	if err != nil {
		return nil, err
	}
	var keys []ssh.PublicKey
	for len(bytes.TrimSpace(data)) > 0 {
		key, _, _, rest, err := ssh.ParseAuthorizedKey(data)
		if err != nil {
			break
		}
		keys, data = append(keys, key), rest
	}
	if len(keys) == 0 {
		return nil, ErrNoKeys
	}
	return keys, nil
}

// keyChecker is the public-key callback: a key is accepted when its wire form
// equals one of the authorized keys'.
func keyChecker(authorized []ssh.PublicKey) func(ssh.ConnMetadata, ssh.PublicKey) (*ssh.Permissions, error) {
	return func(meta ssh.ConnMetadata, key ssh.PublicKey) (*ssh.Permissions, error) {
		wire := key.Marshal()
		for _, k := range authorized {
			if bytes.Equal(k.Marshal(), wire) {
				return &ssh.Permissions{Extensions: map[string]string{"fingerprint": ssh.FingerprintSHA256(key)}}, nil
			}
		}
		return nil, ErrUnknownKey
	}
}
