package store

import (
	"encoding/json"
	"errors"
	"io/fs"
	"os"
	"path/filepath"
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// journalFile holds the chunked uploads in progress.
const journalFile = "uploads.json"

// fileJournal is uploads.Journal over <dir>/uploads.json, written the same
// atomic way as the configuration.
type fileJournal struct {
	mu   sync.Mutex // serialises writes of path
	path string
}

// OpenJournal is the uploads journal in the state directory dir.
func OpenJournal(dir string) (uploads.Journal, error) {
	if err := ensureDir(dir); err != nil {
		return nil, err
	}
	return &fileJournal{path: filepath.Join(dir, journalFile)}, nil
}

func (j *fileJournal) Load() ([]uploads.Record, error) {
	raw, err := os.ReadFile(j.path)
	if errors.Is(err, fs.ErrNotExist) {
		return nil, nil
	}
	if err != nil {
		return nil, ErrRead
	}
	var recs []uploads.Record
	if err := json.Unmarshal(raw, &recs); err != nil {
		return nil, ErrCorrupt
	}
	return recs, nil
}

func (j *fileJournal) Save(recs []uploads.Record) error {
	raw, err := json.Marshal(recs)
	if err != nil {
		return ErrWrite
	}
	j.mu.Lock()
	defer j.mu.Unlock()
	return writeAtomic(j.path, raw)
}
