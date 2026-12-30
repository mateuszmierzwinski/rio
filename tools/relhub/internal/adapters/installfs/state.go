// SPDX-License-Identifier: MIT

package installfs

import (
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"strings"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

const (
	recordSuffix = ".json"
	maxRecord    = 64 << 10 // a record is a few hundred bytes
)

// state is the state directory: one <name>.json per installed program.
type state struct {
	dir string
}

// State is the directory that remembers what is installed.
func State(dir string) client.State {
	return &state{dir: dir}
}

// Load implements client.State. A record that cannot be read as one is an
// error, never "nothing installed": that answer would switch the rollback
// protection off.
func (s *state) Load(name string) (client.Record, bool, error) {
	if !manifest.ValidName(name) {
		return client.Record{}, false, manifest.ErrName
	}
	file, err := os.Open(filepath.Join(s.dir, name+recordSuffix)) // #nosec G304 -- the name passed the manifest grammar
	if errors.Is(err, fs.ErrNotExist) {
		return client.Record{}, false, nil
	}
	if err != nil {
		return client.Record{}, false, err
	}
	defer func() { _ = file.Close() }()
	return decodeRecord(file, name)
}

// decodeRecord reads one record and insists that it is name's.
func decodeRecord(file io.Reader, name string) (client.Record, bool, error) {
	text, err := io.ReadAll(io.LimitReader(file, maxRecord))
	if err != nil {
		return client.Record{}, false, err
	}
	var record client.Record
	if err := json.Unmarshal(text, &record); err != nil || record.Name != name {
		return client.Record{}, false, fmt.Errorf("%w: %s", ErrRecord, name)
	}
	return record, true, nil
}

// Save implements client.State: written beside its place and renamed, so a
// record is whole or absent.
func (s *state) Save(record client.Record) error {
	if !manifest.ValidName(record.Name) {
		return manifest.ErrName
	}
	text, err := json.MarshalIndent(record, "", "  ")
	if err != nil {
		return err
	}
	if err := os.MkdirAll(s.dir, 0o755); err != nil { // #nosec G301 -- what is installed is not a secret
		return err
	}
	return writeAtomically(filepath.Join(s.dir, record.Name+recordSuffix), text)
}

// writeAtomically writes text to a temporary file beside path and renames it.
// A temporary file that could not be written, closed or renamed is removed.
func writeAtomically(path string, text []byte) error {
	file, err := os.CreateTemp(filepath.Dir(path), ".record-*")
	if err != nil {
		return err
	}
	if err := writeSynced(file, text); err != nil {
		return errors.Join(err, os.Remove(file.Name()))
	}
	if err := os.Rename(file.Name(), path); err != nil {
		return errors.Join(err, os.Remove(file.Name()))
	}
	return nil
}

// writeSynced writes text to file, flushes it to the disk and closes it. The
// close is part of the write: its error is the write's.
func writeSynced(file *os.File, text []byte) (err error) {
	defer func() { err = errors.Join(err, file.Close()) }()
	if _, err := file.Write(text); err != nil {
		return err
	}
	return file.Sync()
}

// Names implements client.State. A state directory that does not exist yet
// is a machine with nothing installed.
func (s *state) Names() ([]string, error) {
	entries, err := os.ReadDir(s.dir)
	if errors.Is(err, fs.ErrNotExist) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	var names []string
	for _, entry := range entries {
		name, isRecord := strings.CutSuffix(entry.Name(), recordSuffix)
		if isRecord && entry.Type().IsRegular() && manifest.ValidName(name) {
			names = append(names, name)
		}
	}
	return names, nil
}
