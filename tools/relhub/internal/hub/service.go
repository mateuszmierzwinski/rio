// SPDX-License-Identifier: MIT

package hub

import (
	"context"
	"crypto/sha256"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// service is the hub's core. Its fields are set once and only read, so it is
// safe for any number of requests at a time; what is shared is the Store,
// which guards itself.
type service struct {
	store       Store
	ring        trust.Ring
	clock       Clock
	maxArtifact int64
}

// New is a hub over a store, trusting the publishers in ring and accepting
// artifacts of at most maxArtifact bytes.
func New(store Store, ring trust.Ring, clock Clock, maxArtifact int64) Service {
	return &service{store: store, ring: ring, clock: clock, maxArtifact: maxArtifact}
}

// Publish implements Service. The cheap refusals come first, so nothing is
// read from body for a release that could never be stored; then the body is
// counted and hashed as it is received, and only bytes that match the signed
// manifest are committed.
func (s *service) Publish(ctx context.Context, submission Submission, body io.Reader) (proto.Release, error) {
	if err := s.admit(ctx, submission); err != nil {
		return proto.Release{}, err
	}
	staged, err := s.store.Stage(ctx)
	if err != nil {
		return proto.Release{}, err
	}
	defer func() { _ = staged.Discard() }()
	if err := receive(staged, body, submission.Manifest); err != nil {
		return proto.Release{}, err
	}
	release := s.releaseOf(submission)
	if err := staged.Commit(release); err != nil {
		return proto.Release{}, err
	}
	return release, nil
}

// admit refuses a submission by what it says, before its artifact is read.
func (s *service) admit(ctx context.Context, submission Submission) error {
	if err := manifest.Validate(submission.Manifest); err != nil {
		return err
	}
	if !ValidDescription(submission.Description) {
		return ErrDescription
	}
	if submission.Manifest.Size > s.maxArtifact {
		return ErrTooLarge
	}
	if err := trust.Check(s.ring, submission.Manifest, submission.KeyID, submission.Signature); err != nil {
		return err
	}
	exists, err := s.store.Exists(ctx, submission.Manifest)
	if err != nil {
		return err
	}
	if exists {
		return ErrExists
	}
	return nil
}

// receive copies at most one byte more than the signed size from body into
// staged, and accepts only the signed size with the signed digest. The extra
// byte is how an over-long body is noticed without reading all of it.
func receive(staged io.Writer, body io.Reader, m manifest.Manifest) error {
	digest := sha256.New()
	n, err := io.Copy(io.MultiWriter(staged, digest), io.LimitReader(body, m.Size+1))
	if err != nil {
		return err
	}
	return manifest.CheckPayload(m, n, digest.Sum(nil))
}

// releaseOf is the release a checked submission becomes.
func (s *service) releaseOf(submission Submission) proto.Release {
	return proto.Release{
		Manifest:    submission.Manifest,
		Description: submission.Description,
		Published:   s.clock.Now().Unix(),
		Signature:   keys.EncodeSignature(submission.Signature),
		KeyID:       submission.KeyID,
	}
}

// Index implements Service.
func (s *service) Index(ctx context.Context) (proto.Index, error) {
	releases, err := s.store.Releases(ctx)
	if err != nil {
		return proto.Index{}, err
	}
	return Group(releases), nil
}

// Program implements Service.
func (s *service) Program(ctx context.Context, name string) (proto.Program, error) {
	if !manifest.ValidName(name) {
		return proto.Program{}, ErrNotFound
	}
	index, err := s.Index(ctx)
	if err != nil {
		return proto.Program{}, err
	}
	for _, program := range index.Programs {
		if program.Name == name {
			return program, nil
		}
	}
	return proto.Program{}, ErrNotFound
}

// Open implements Service. A name, version or target outside its grammar is
// simply not found: it never reaches the store, so it never becomes a path.
func (s *service) Open(ctx context.Context, wanted manifest.Manifest) (io.ReadCloser, proto.Release, error) {
	if !manifest.ValidName(wanted.Name) || !manifest.ValidVersion(wanted.Version) || !manifest.ValidTarget(wanted.Target) {
		return nil, proto.Release{}, ErrNotFound
	}
	return s.store.Open(ctx, wanted)
}
