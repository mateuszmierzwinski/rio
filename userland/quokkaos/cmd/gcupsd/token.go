package main

import (
	"crypto/rand"
	"encoding/hex"
	"os"
	"path/filepath"
)

// fileToken is the administrator's word: made anew at each start and kept
// in a file only root reads, as CUPS keeps its local certificate. A tool
// run by root reads it and sends it; nobody else can. The word is kept
// nowhere but in the file: it is read for each request that shows one
// (Rule 22.1).
type fileToken struct {
	path string
}

// newFileToken makes a word and writes it at path.
func newFileToken(path string) (*fileToken, error) {
	raw := make([]byte, 24)
	if _, err := rand.Read(raw); err != nil {
		return nil, err
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o750); err != nil {
		return nil, err
	}
	return &fileToken{path: path}, os.WriteFile(path, []byte(hex.EncodeToString(raw)), 0o600)
}

// Token gives the word, or nothing when the file cannot be read: nothing
// matches no request.
func (t *fileToken) Token() string {
	word, err := os.ReadFile(t.path)
	if err != nil {
		return ""
	}
	return string(word)
}
