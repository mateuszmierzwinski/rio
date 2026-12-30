// SPDX-License-Identifier: MIT

package diskstore

import (
	"bytes"
	"context"
	"errors"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

var ctx = context.Background()

func open(t *testing.T) (hub.Store, string) {
	t.Helper()
	root := t.TempDir()
	store, err := New(root)
	if err != nil {
		t.Fatal(err)
	}
	return store, root
}

// put stores body as the release m and returns Commit's verdict.
func put(t *testing.T, store hub.Store, m manifest.Manifest, body string) error {
	t.Helper()
	staged, err := store.Stage(ctx)
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = staged.Discard() }()
	if _, err := io.WriteString(staged, body); err != nil {
		t.Fatal(err)
	}
	return staged.Commit(proto.Release{Manifest: m, Description: "d"})
}

func stagingIsEmpty(t *testing.T, root string) bool {
	t.Helper()
	entries, err := os.ReadDir(filepath.Join(root, stagingDir))
	if err != nil {
		t.Fatal(err)
	}
	return len(entries) == 0
}

func TestPutThenRead(t *testing.T) {
	store, root := open(t)
	if err := put(t, store, good, "abc"); err != nil {
		t.Fatal(err)
	}
	if ok, err := store.Exists(ctx, good); !ok || err != nil {
		t.Fatalf("Exists: %v, %v", ok, err)
	}
	reader, release, err := store.Open(ctx, good)
	if err != nil || release.Description != "d" {
		t.Fatalf("Open: %+v, %v", release, err)
	}
	defer func() { _ = reader.Close() }()
	if body, _ := io.ReadAll(reader); !bytes.Equal(body, []byte("abc")) {
		t.Fatalf("body %q", body)
	}
	if all, err := store.Releases(ctx); err != nil || len(all) != 1 || all[0].Name != "editor" {
		t.Fatalf("Releases: %+v, %v", all, err)
	}
	if !stagingIsEmpty(t, root) {
		t.Fatal("a committed upload left its staging directory behind")
	}
}

func TestAReleaseIsNeverReplaced(t *testing.T) {
	store, root := open(t)
	if err := put(t, store, good, "abc"); err != nil {
		t.Fatal(err)
	}
	if err := put(t, store, good, "xyz"); !errors.Is(err, hub.ErrExists) {
		t.Fatalf("got %v", err)
	}
	reader, _, _ := store.Open(ctx, good)
	defer func() { _ = reader.Close() }()
	if body, _ := io.ReadAll(reader); string(body) != "abc" {
		t.Fatalf("the first release was overwritten: %q", body)
	}
	if !stagingIsEmpty(t, root) {
		t.Fatal("a refused upload was left in staging")
	}
}

func TestDiscardLeavesNothing(t *testing.T) {
	store, root := open(t)
	staged, err := store.Stage(ctx)
	if err != nil {
		t.Fatal(err)
	}
	_, _ = io.WriteString(staged, "half an upload")
	if err := staged.Discard(); err != nil {
		t.Fatal(err)
	}
	if all, _ := store.Releases(ctx); len(all) != 0 || !stagingIsEmpty(t, root) {
		t.Fatal("a discarded upload left something behind")
	}
}

func TestMissingAndMalformedAreNotFound(t *testing.T) {
	store, _ := open(t)
	for _, wanted := range []manifest.Manifest{good, {Name: "..", Version: "1.1.5", Target: "riscv64"}} {
		if _, _, err := store.Open(ctx, wanted); !errors.Is(err, hub.ErrNotFound) {
			t.Errorf("%+v: got %v", wanted, err)
		}
	}
	if ok, err := store.Exists(ctx, good); ok || err != nil {
		t.Fatalf("Exists: %v, %v", ok, err)
	}
	if _, err := store.Exists(ctx, manifest.Manifest{Name: "../x"}); !errors.Is(err, hub.ErrNotFound) {
		t.Fatalf("got %v", err)
	}
}

func TestCommitRefusesAManifestThatIsNotAPath(t *testing.T) {
	store, _ := open(t)
	bad := good
	bad.Name = "../../escape"
	if err := put(t, store, bad, "abc"); !errors.Is(err, hub.ErrNotFound) {
		t.Fatalf("got %v", err)
	}
}

// Files dropped into the tree by hand are not announced as releases.
func TestStrayFilesAreNotReleases(t *testing.T) {
	store, root := open(t)
	stray := filepath.Join(root, releasesDir, "editor", "1.1.5", "riscv64")
	if err := os.MkdirAll(stray, 0o750); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(stray, releaseFile), []byte(`{"name":"shell"}`), 0o600); err != nil {
		t.Fatal(err)
	}
	if all, _ := store.Releases(ctx); len(all) != 0 {
		t.Fatalf("announced %+v", all)
	}
}

func TestNewClearsOldStaging(t *testing.T) {
	root := t.TempDir()
	leftover := filepath.Join(root, stagingDir, "upload-old")
	if err := os.MkdirAll(leftover, 0o750); err != nil {
		t.Fatal(err)
	}
	if _, err := New(root); err != nil {
		t.Fatal(err)
	}
	if !stagingIsEmpty(t, root) {
		t.Fatal("an interrupted upload survived a restart")
	}
}

func TestReleasesStopsWhenCancelled(t *testing.T) {
	store, _ := open(t)
	if err := put(t, store, good, "abc"); err != nil {
		t.Fatal(err)
	}
	cancelled, cancel := context.WithCancel(ctx)
	cancel()
	if _, err := store.Releases(cancelled); !errors.Is(err, context.Canceled) {
		t.Fatalf("got %v", err)
	}
}

// A release directory half moved in by a hub that stopped is never listed or
// served, and does not stand in the way of publishing that release again.
func TestAHalfMovedReleaseIsNotARelease(t *testing.T) {
	root := t.TempDir()
	left := filepath.Join(root, releasesDir, "hello", "1.1.1", incomingPrefix+"riscv64")
	if err := os.MkdirAll(left, 0o750); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(left, artifactFile), []byte("half"), 0o640); err != nil {
		t.Fatal(err)
	}
	if got := subdirs(filepath.Join(root, releasesDir, "hello", "1.1.1")); len(got) != 1 || got[0] != incomingPrefix+"riscv64" {
		t.Fatalf("the test's own setup: %v", got)
	}
	staging := filepath.Join(root, "staging", "upload-1")
	if err := os.MkdirAll(staging, 0o750); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{artifactFile, releaseFile} {
		if err := os.WriteFile(filepath.Join(staging, name), []byte("whole"), 0o640); err != nil {
			t.Fatal(err)
		}
	}
	final := filepath.Join(root, releasesDir, "hello", "1.1.1", "riscv64")
	if err := moveIn(staging, final); err != nil {
		t.Fatal(err)
	}
	if got, err := os.ReadFile(filepath.Join(final, artifactFile)); err != nil || string(got) != "whole" {
		t.Errorf("%q, %v", got, err)
	}
	if _, err := os.Stat(left); !errors.Is(err, fs.ErrNotExist) {
		t.Errorf("the half-moved directory is still there: %v", err)
	}
	if _, err := os.Stat(staging); !errors.Is(err, fs.ErrNotExist) {
		t.Errorf("the staging directory is still there: %v", err)
	}
}
