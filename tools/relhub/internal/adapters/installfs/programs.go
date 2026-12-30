// SPDX-License-Identifier: MIT

// Package installfs is the board's disk as rio-get uses it.
package installfs

import (
	"crypto/sha256"
	"errors"
	"io"
	"io/fs"
	"os"
	"path/filepath"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

const (
	previousSuffix = ".prev"
	programMode    = 0o755
)

// programs is the install directory. It holds a path and nothing else.
type programs struct {
	root string
}

// Programs is the directory programs are installed into.
func Programs(root string) client.Files {
	return &programs{root: root}
}

// path is where name is installed, or an error for a name that is not one.
// The core checks names first; this is the last line before the disk.
func (p *programs) path(name string) (string, error) {
	if !manifest.ValidName(name) {
		return "", manifest.ErrName
	}
	return filepath.Join(p.root, name), nil
}

// Stage implements client.Files: a hidden temporary file in the install
// directory itself, so the final rename never crosses a filesystem.
func (p *programs) Stage(name string) (client.Staged, error) {
	final, err := p.path(name)
	if err != nil {
		return nil, err
	}
	file, err := os.CreateTemp(p.root, "."+name+".new-*")
	if err != nil {
		return nil, err
	}
	return &staged{file: file, final: final}, nil
}

// Digest implements client.Files.
func (p *programs) Digest(name string) (int64, []byte, error) {
	path, err := p.path(name)
	if err != nil {
		return 0, nil, err
	}
	file, err := os.Open(path) // #nosec G304 -- the name passed the manifest grammar
	if err != nil {
		return 0, nil, err
	}
	defer func() { _ = file.Close() }()
	digest := sha256.New()
	n, err := io.Copy(digest, file)
	return n, digest.Sum(nil), err
}

// staged is a program being received. It belongs to one install.
type staged struct {
	file      *os.File
	final     string
	committed bool
}

// Write implements io.Writer.
func (s *staged) Write(p []byte) (int, error) { return s.file.Write(p) }

// Commit implements client.Staged: the file is flushed and made executable,
// the program it replaces is kept, and one rename puts it in place. At no
// moment is there no program under the name.
func (s *staged) Commit() error {
	if err := s.file.Chmod(programMode); err != nil {
		return err
	}
	if err := s.file.Sync(); err != nil {
		return err
	}
	if err := s.file.Close(); err != nil {
		return err
	}
	if err := keepPrevious(s.final); err != nil {
		return err
	}
	if err := os.Rename(s.file.Name(), s.final); err != nil {
		return err
	}
	s.committed = true
	return nil
}

// Discard implements client.Staged.
func (s *staged) Discard() error {
	_ = s.file.Close()
	if s.committed {
		return nil
	}
	return os.Remove(s.file.Name())
}

// keepPrevious makes <final>.prev a second name of the installed program,
// if there is one. A hard link where the filesystem has them, a copy where
// it does not; the program itself is not moved either way.
func keepPrevious(final string) error {
	if _, err := os.Lstat(final); errors.Is(err, fs.ErrNotExist) {
		return nil
	}
	previous := final + previousSuffix
	if err := os.Remove(previous); err != nil && !errors.Is(err, fs.ErrNotExist) {
		return err
	}
	if os.Link(final, previous) == nil {
		return nil
	}
	return copyFile(final, previous)
}

// copyFile copies a program to a new file with the program's mode. A copy
// that could not be closed is a failed copy: the close is where a full disk
// may first be reported.
func copyFile(from, to string) (err error) {
	source, err := os.Open(from) // #nosec G304 -- an installed program's own path
	if err != nil {
		return err
	}
	defer func() { _ = source.Close() }()
	target, err := os.OpenFile(to, os.O_WRONLY|os.O_CREATE|os.O_EXCL, programMode) // #nosec G302 G304 -- a program must be executable
	if err != nil {
		return err
	}
	defer func() { err = errors.Join(err, target.Close()) }()
	if _, err := io.Copy(target, source); err != nil {
		return err
	}
	return target.Sync()
}
