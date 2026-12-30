// SPDX-License-Identifier: MIT

// Package hub is the release hub's core: it decides whether a submitted
// release may be stored, and answers what is stored. It never signs and
// holds no private key; it checks the publisher's signature so that it does
// not hand out what a board would refuse anyway.
package hub

import (
	"context"
	"io"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// Service is what the HTTP controller asks of the hub.
type Service interface {
	// Publish stores a release after checking its grammar, its signature and
	// that body is exactly the artifact the manifest names.
	Publish(ctx context.Context, submission Submission, body io.Reader) (proto.Release, error)
	// Index lists every program, by name, each with its releases newest first.
	Index(ctx context.Context) (proto.Index, error)
	// Program is one program's releases, or ErrNotFound.
	Program(ctx context.Context, name string) (proto.Program, error)
	// Open is a stored artifact and its release, or ErrNotFound.
	Open(ctx context.Context, wanted manifest.Manifest) (io.ReadCloser, proto.Release, error)
}

// Store keeps releases. A stored release is never changed or replaced.
type Store interface {
	// Releases is every stored release, in no particular order.
	Releases(ctx context.Context) ([]proto.Release, error)
	// Exists reports whether that name, version and target is already stored.
	Exists(ctx context.Context, wanted manifest.Manifest) (bool, error)
	// Stage opens a place to receive an artifact that is not yet a release.
	Stage(ctx context.Context) (Staged, error)
	// Open is a stored artifact and its release, or ErrNotFound.
	Open(ctx context.Context, wanted manifest.Manifest) (io.ReadCloser, proto.Release, error)
}

// Staged is an artifact being received. It becomes a release only by
// Commit, all at once; until then nobody can see it.
type Staged interface {
	io.Writer
	// Commit makes the received bytes the release, or fails with ErrExists.
	Commit(release proto.Release) error
	// Discard drops what was received. After Commit it does nothing.
	Discard() error
}

// Clock tells the time a release is published at.
type Clock interface {
	Now() time.Time
}
