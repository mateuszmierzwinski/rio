// Package store keeps fssd's configuration as one JSON document in the
// state directory: read once at start, rewritten atomically (a temporary
// file beside it, fsync, rename, fsync of the directory) on every change, so
// a power cut leaves either the old file or the new one, never half of one.
// No database: the document is a few kilobytes and changes only when an
// administrator clicks something.
package store

import (
	"encoding/json"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
)

// File names inside the state directory.
const (
	configFile = "config.json"
	dirMode    = 0o700
	fileMode   = 0o600
)

// fileRepository is config.Repository over <dir>/config.json.
type fileRepository struct {
	mu   sync.Mutex // protects doc and serialises writes of path
	path string
	doc  config.Document
}

// Open loads (or, the first time, creates) the configuration in dir. The
// directory is made 0700 and the file is written 0600: it holds password
// hashes and sealed secrets.
func Open(dir string) (config.Repository, error) {
	if err := ensureDir(dir); err != nil {
		return nil, err
	}
	r := &fileRepository{path: filepath.Join(dir, configFile)}
	doc, err := r.load()
	if err != nil {
		return nil, err
	}
	r.doc = config.Normalize(doc)
	return r, nil
}

// ensureDir makes the state directory if missing and tightens its mode.
func ensureDir(dir string) error {
	if err := os.MkdirAll(dir, dirMode); err != nil {
		return ErrStateDir
	}
	if err := os.Chmod(dir, dirMode); err != nil { // #nosec G302 -- a directory: 0700 is owner-only, the x bit is what lets the owner enter it
		return ErrStateDir
	}
	return nil
}

// load reads the document; a missing file is an empty configuration.
func (r *fileRepository) load() (config.Document, error) {
	raw, err := os.ReadFile(r.path)
	if errors.Is(err, fs.ErrNotExist) {
		return config.Document{}, nil
	}
	if err != nil {
		return config.Document{}, ErrRead
	}
	var doc config.Document
	if err := json.Unmarshal(raw, &doc); err != nil {
		return config.Document{}, ErrCorrupt
	}
	return doc, nil
}

func (r *fileRepository) Snapshot() config.Document {
	r.mu.Lock()
	defer r.mu.Unlock()
	return config.Clone(r.doc)
}

func (r *fileRepository) Update(fn func(doc *config.Document) error) error {
	r.mu.Lock()
	defer r.mu.Unlock()
	next := config.Clone(r.doc)
	if err := fn(&next); err != nil {
		return err
	}
	next = config.Normalize(next)
	raw, err := json.MarshalIndent(next, "", "  ")
	if err != nil {
		return ErrWrite
	}
	if err := writeAtomic(r.path, raw); err != nil {
		return err
	}
	r.doc = next
	return nil
}
