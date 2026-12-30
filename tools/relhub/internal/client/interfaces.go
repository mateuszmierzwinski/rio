// SPDX-License-Identifier: MIT

// Package client is rio-get's core: it installs and updates programs from a
// release hub that it does not trust. What it trusts is the publisher keys
// held on the machine: a release is installed only when one of them signed
// exactly the name, version, target, size and digest of the bytes received.
package client

import (
	"context"
	"io"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// Service is what the rio-get command asks for.
type Service interface {
	// List is every program the hub offers this machine or that is installed.
	List(ctx context.Context) ([]Row, error)
	// Install installs the newest release of one program. Unless force is
	// set, a release that is not newer than the installed one is refused.
	Install(ctx context.Context, name string, force bool) (Result, error)
	// Update brings the named programs (all installed ones when none is
	// named) to their newest release. A program already there is not an error.
	Update(ctx context.Context, names []string, force bool) ([]Result, error)
	// Verify checks an installed program against what was recorded and
	// signed when it was installed. It asks the hub nothing.
	Verify(ctx context.Context, name string) (Result, error)
}

// Hub is the release hub as the client sees it. Nothing it says is believed
// until a trusted key has confirmed it.
type Hub interface {
	// Index is the hub's index.
	Index(ctx context.Context) (proto.Index, error)
	// Download writes the artifact wanted names into w and returns how many
	// bytes arrived. It never delivers more than one byte over wanted.Size.
	Download(ctx context.Context, wanted manifest.Manifest, w io.Writer) (int64, error)
}

// Files is the directory programs are installed into.
type Files interface {
	// Stage opens a temporary file beside where name will be installed.
	Stage(name string) (Staged, error)
	// Digest is the size and the SHA-256 of the installed program name.
	Digest(name string) (int64, []byte, error)
}

// Staged is a program being received. Until Commit the installed program is
// untouched.
type Staged interface {
	io.Writer
	// Commit makes the received bytes the program, keeping the one it
	// replaces as <name>.prev.
	Commit() error
	// Discard drops what was received. After Commit it does nothing.
	Discard() error
}

// State remembers what is installed: it is what makes a rollback refusable.
type State interface {
	// Load is the record of one program, and whether there is one.
	Load(name string) (Record, bool, error)
	// Save replaces the record of one program.
	Save(record Record) error
	// Names is every program that has a record.
	Names() ([]string, error)
}

// Clock tells when a program was installed.
type Clock interface {
	Now() time.Time
}
