// SPDX-License-Identifier: MIT

package diskstore

import (
	"encoding/json"
	"os"
	"path/filepath"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// staged is one upload in its staging directory. It belongs to the one
// request that receives it, so it has no lock of its own.
type staged struct {
	store     *store
	dir       string
	file      *os.File
	committed bool
}

// Write implements io.Writer: the artifact's bytes, as they arrive.
func (s *staged) Write(p []byte) (int, error) { return s.file.Write(p) }

// Commit implements hub.Staged: the artifact is flushed, its description is
// written beside it, and the directory is renamed into the tree.
func (s *staged) Commit(release proto.Release) error {
	if err := s.seal(release); err != nil {
		return err
	}
	final := releasePath(s.store.tree(), release.Manifest)
	if final == "" {
		return hub.ErrNotFound
	}
	if err := os.MkdirAll(filepath.Dir(final), 0o750); err != nil {
		return err
	}
	if err := s.store.adopt(s.dir, final); err != nil {
		return err
	}
	s.committed = true
	return nil
}

// seal finishes the staging directory's two files.
func (s *staged) seal(release proto.Release) error {
	if err := s.file.Sync(); err != nil {
		return err
	}
	if err := s.file.Close(); err != nil {
		return err
	}
	text, err := json.MarshalIndent(release, "", "  ")
	if err != nil {
		return err
	}
	return os.WriteFile(filepath.Join(s.dir, releaseFile), text, 0o640) // #nosec G306 -- group-readable for a backup user; nothing here is secret
}

// adopt moves a sealed staging directory to its place in the tree, unless
// that release is already there. The check and the move are one step under
// the tree's lock, so two uploads of one version cannot both win.
func (s *store) adopt(dir, final string) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	taken, err := exists(final)
	if err != nil {
		return err
	}
	if taken {
		return hub.ErrExists
	}
	return moveIn(dir, final)
}

// moveIn makes the staged directory the release directory `final`. The
// release still appears by ONE rename, but of a directory that already
// stands beside its final name: the staged files are first moved into a
// hidden neighbour of `final`, and that neighbour is renamed. A directory is
// never moved from one parent to another, which not every filesystem can do
// (minikern's XFS answers "operation not supported"; found on the board,
// 2026-12-30). A hidden neighbour left by a hub that stopped half way is
// not a release (its name fails the grammar, so nothing lists or serves it)
// and is removed the next time the same release is published.
func moveIn(dir, final string) error {
	beside := filepath.Join(filepath.Dir(final), incomingPrefix+filepath.Base(final))
	if err := os.RemoveAll(beside); err != nil {
		return err
	}
	if err := os.Mkdir(beside, 0o750); err != nil {
		return err
	}
	for _, name := range []string{artifactFile, releaseFile} {
		if err := os.Rename(filepath.Join(dir, name), filepath.Join(beside, name)); err != nil {
			_ = os.RemoveAll(beside)
			return err
		}
	}
	if err := os.Rename(beside, final); err != nil {
		_ = os.RemoveAll(beside)
		return err
	}
	return os.Remove(dir)
}

// Discard implements hub.Staged. Closing twice is harmless; after a commit
// the directory is no longer staging and is left alone.
func (s *staged) Discard() error {
	_ = s.file.Close()
	if s.committed {
		return nil
	}
	return os.RemoveAll(s.dir)
}
