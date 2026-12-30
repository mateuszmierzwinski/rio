// SPDX-License-Identifier: MIT

// Package diskstore keeps the hub's releases in a directory:
//
//	<data>/releases/<name>/<version>/<target>/artifact
//	<data>/releases/<name>/<version>/<target>/release.json
//	<data>/staging/<random>/                    an upload not yet a release
//
// A release appears by one rename of its staging directory, so a reader sees
// all of it or none of it, and it is never written to again.
package diskstore

import (
	"context"
	"errors"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"sync"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

const (
	releasesDir = "releases"
	stagingDir  = "staging"
	// incomingPrefix leads the name of a release directory being filled beside its final name.
	incomingPrefix = ".incoming-"
	artifactFile   = "artifact"
	releaseFile    = "release.json"
	maxRelease     = 64 << 10 // release.json is a few hundred bytes
)

// store is the releases tree. mu protects the tree's shape: a commit (the
// existence check and the rename) holds it for writing, a listing for
// reading, so "already published" can never be decided on a stale look.
type store struct {
	mu   sync.RWMutex
	root string
}

// New opens (and if needed creates) a store under root. Staging directories
// left by a hub that was stopped mid-upload are removed.
func New(root string) (hub.Store, error) {
	if err := os.RemoveAll(filepath.Join(root, stagingDir)); err != nil {
		return nil, err
	}
	for _, dir := range []string{releasesDir, stagingDir} {
		if err := os.MkdirAll(filepath.Join(root, dir), 0o750); err != nil {
			return nil, err
		}
	}
	return &store{root: root}, nil
}

// tree is the releases directory.
func (s *store) tree() string { return filepath.Join(s.root, releasesDir) }

// Releases implements hub.Store by walking name/version/target.
func (s *store) Releases(ctx context.Context) ([]proto.Release, error) {
	s.mu.RLock()
	defer s.mu.RUnlock()
	var all []proto.Release
	for _, name := range subdirs(s.tree()) {
		for _, version := range subdirs(filepath.Join(s.tree(), name)) {
			if err := ctx.Err(); err != nil {
				return nil, err
			}
			all = append(all, s.targets(name, version)...)
		}
	}
	return all, nil
}

// targets is every readable release of one version.
func (s *store) targets(name, version string) []proto.Release {
	var found []proto.Release
	for _, target := range subdirs(filepath.Join(s.tree(), name, version)) {
		if release, err := s.read(manifest.Manifest{Name: name, Version: version, Target: target}); err == nil {
			found = append(found, release)
		}
	}
	return found
}

// subdirs is the names of a directory's subdirectories; none when it cannot
// be read.
func subdirs(dir string) []string {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil
	}
	var names []string
	for _, entry := range entries {
		if entry.IsDir() {
			names = append(names, entry.Name())
		}
	}
	return names
}

// read is the stored description of one release, or hub.ErrNotFound.
func (s *store) read(wanted manifest.Manifest) (proto.Release, error) {
	dir := releasePath(s.tree(), wanted)
	if dir == "" {
		return proto.Release{}, hub.ErrNotFound
	}
	file, err := os.Open(filepath.Join(dir, releaseFile)) // #nosec G304 -- every part passed the manifest grammar
	if err != nil {
		return proto.Release{}, hub.ErrNotFound
	}
	defer func() { _ = file.Close() }()
	text, err := io.ReadAll(io.LimitReader(file, maxRelease))
	if err != nil {
		return proto.Release{}, err
	}
	release, ok := decodeRelease(text, wanted)
	if !ok {
		return proto.Release{}, hub.ErrNotFound
	}
	return release, nil
}

// Exists implements hub.Store.
func (s *store) Exists(_ context.Context, wanted manifest.Manifest) (bool, error) {
	dir := releasePath(s.tree(), wanted)
	if dir == "" {
		return false, hub.ErrNotFound
	}
	s.mu.RLock()
	defer s.mu.RUnlock()
	return exists(dir)
}

// exists reports whether anything is at path.
func exists(path string) (bool, error) {
	_, err := os.Lstat(path)
	if errors.Is(err, fs.ErrNotExist) {
		return false, nil
	}
	return err == nil, err
}

// Open implements hub.Store. The file is the caller's to close.
func (s *store) Open(_ context.Context, wanted manifest.Manifest) (io.ReadCloser, proto.Release, error) {
	s.mu.RLock()
	defer s.mu.RUnlock()
	release, err := s.read(wanted)
	if err != nil {
		return nil, proto.Release{}, err
	}
	file, err := os.Open(filepath.Join(releasePath(s.tree(), wanted), artifactFile)) // #nosec G304 -- as in read
	if err != nil {
		return nil, proto.Release{}, hub.ErrNotFound
	}
	return file, release, nil
}

// Stage implements hub.Store: a private directory with an empty artifact.
func (s *store) Stage(context.Context) (hub.Staged, error) {
	dir, err := os.MkdirTemp(filepath.Join(s.root, stagingDir), "upload-")
	if err != nil {
		return nil, err
	}
	file, err := os.OpenFile(filepath.Join(dir, artifactFile), os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o640) // #nosec G302 G304 -- a fixed name in a directory made here; group-readable for a backup user, as release.json is: an artifact is published to everyone
	if err != nil {
		_ = os.RemoveAll(dir)
		return nil, err
	}
	return &staged{store: s, dir: dir, file: file}, nil
}
