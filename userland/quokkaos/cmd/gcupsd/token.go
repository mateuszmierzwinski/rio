package main

import (
	"crypto/rand"
	"encoding/hex"
	"os"
	"path/filepath"
)

// fileToken is the administrator's word: made anew at each start and kept
// in a file only root reads, as CUPS keeps its local certificate. A tool
// run by root reads it and sends it; nobody else can.
type fileToken struct {
	token string
}

// newFileToken makes a word and writes it at path.
func newFileToken(path string) (*fileToken, error) {
	raw := make([]byte, 24)
	if _, err := rand.Read(raw); err != nil {
		return nil, err
	}
	t := &fileToken{token: hex.EncodeToString(raw)}
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		return nil, err
	}
	return t, os.WriteFile(path, []byte(t.token), 0o600)
}

// Token gives the word.
func (t *fileToken) Token() string { return t.token }
