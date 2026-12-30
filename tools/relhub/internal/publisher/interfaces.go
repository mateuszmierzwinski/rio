// SPDX-License-Identifier: MIT

// Package publisher is relsign's core: the publisher's side of a release.
// It is the only place in the project where a private key exists, and it
// exists there for the length of one call.
package publisher

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// Service is what the relsign command asks for.
type Service interface {
	// Keygen makes a new key pair and writes it into dir.
	Keygen(dir string) (KeyPair, error)
	// Sign describes and signs an artifact with the key in keyPath.
	Sign(keyPath string, request Request) (proto.Release, error)
	// Publish signs an artifact and uploads it, authorised by the token in
	// tokenPath.
	Publish(ctx context.Context, keyPath, tokenPath string, request Request) (proto.Release, error)
}

// Secrets reads a small secret file: a private key or a token. The bytes are
// the caller's to zero.
type Secrets interface {
	Read(path string) ([]byte, error)
}

// KeyWriter stores a new key pair, never over an existing one.
type KeyWriter interface {
	Write(dir, id string, private, public []byte) (KeyPair, error)
}

// Artifacts opens the file to be released.
type Artifacts interface {
	Open(path string) (io.ReadSeekCloser, error)
}

// Uploader sends a signed release to a hub. The token is used for the one
// request and not kept.
type Uploader interface {
	Publish(ctx context.Context, token []byte, release proto.Release, artifact io.Reader) error
}
