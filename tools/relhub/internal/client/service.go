// SPDX-License-Identifier: MIT

package client

import (
	"context"
	"crypto/sha256"
	"errors"
	"fmt"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// service is rio-get's core. It is used by one command at a time and keeps
// nothing between calls but its ports.
type service struct {
	ports  Ports
	target string
}

// New is the core for a machine of that target.
func New(ports Ports, target string) Service {
	return &service{ports: ports, target: target}
}

// List implements Service.
func (s *service) List(ctx context.Context) ([]Row, error) {
	index, err := s.ports.Hub.Index(ctx)
	if err != nil {
		return nil, err
	}
	names, err := s.ports.State.Names()
	if err != nil {
		return nil, err
	}
	installed := map[string]string{}
	for _, name := range names {
		if record, found, err := s.ports.State.Load(name); err == nil && found {
			installed[name] = record.Version
		}
	}
	return Rows(index, installed, s.target), nil
}

// Install implements Service.
func (s *service) Install(ctx context.Context, name string, force bool) (Result, error) {
	if !manifest.ValidName(name) {
		return Result{}, manifest.ErrName
	}
	index, err := s.ports.Hub.Index(ctx)
	if err != nil {
		return Result{}, err
	}
	return s.installFrom(ctx, index, name, force)
}

// installFrom installs name from an index already fetched. The order is the
// trust model: the signature is checked before the version is compared, the
// version before a byte is downloaded, and the bytes before they replace
// anything.
func (s *service) installFrom(ctx context.Context, index proto.Index, name string, force bool) (Result, error) {
	release, err := s.trusted(index, name)
	if err != nil {
		return Result{}, err
	}
	previous, err := s.admit(release, force)
	if err != nil {
		return Result{}, err
	}
	if err := s.fetch(ctx, release); err != nil {
		return Result{}, err
	}
	if err := s.ports.State.Save(s.recordOf(release)); err != nil {
		return Result{}, err
	}
	return Result{Name: name, Version: release.Version, Previous: previous, Outcome: outcomeAfter(previous)}, nil
}

// outcomeAfter names an installation by whether something was there before.
func outcomeAfter(previous string) string {
	if previous == "" {
		return OutcomeInstalled
	}
	return OutcomeUpdated
}

// trusted is the newest release of name for this machine, accepted only
// with a signature by a key held here.
func (s *service) trusted(index proto.Index, name string) (proto.Release, error) {
	release, err := Pick(index, name, s.target)
	if err != nil {
		return proto.Release{}, err
	}
	signature, err := keys.DecodeSignature(release.Signature)
	if err != nil {
		return proto.Release{}, trust.ErrBadSignature
	}
	if err := trust.Check(s.ports.Ring, release.Manifest, release.KeyID, signature); err != nil {
		return proto.Release{}, err
	}
	return release, nil
}

// admit is the rollback protection: it returns the installed version (""
// when there is none) and refuses a release that is not newer, unless forced.
func (s *service) admit(release proto.Release, force bool) (string, error) {
	record, found, err := s.ports.State.Load(release.Name)
	if err != nil || !found {
		return "", err
	}
	if force {
		return record.Version, nil
	}
	order, err := manifest.Compare(release.Version, record.Version)
	if err != nil {
		return "", err
	}
	if order <= 0 {
		return "", ErrNotNewer
	}
	return record.Version, nil
}

// fetch downloads a release beside its destination, hashing as it arrives,
// and puts it in place only when size and digest are the signed ones.
func (s *service) fetch(ctx context.Context, release proto.Release) error {
	staged, err := s.ports.Files.Stage(release.Name)
	if err != nil {
		return err
	}
	defer func() { _ = staged.Discard() }()
	digest := sha256.New()
	n, err := s.ports.Hub.Download(ctx, release.Manifest, io.MultiWriter(staged, digest))
	if err != nil {
		return err
	}
	if err := manifest.CheckPayload(release.Manifest, n, digest.Sum(nil)); err != nil {
		return err
	}
	return staged.Commit()
}

// recordOf is what is remembered about a release just installed.
func (s *service) recordOf(release proto.Release) Record {
	return Record{
		Manifest:  release.Manifest,
		Signature: release.Signature,
		KeyID:     release.KeyID,
		Installed: s.ports.Clock.Now().Unix(),
	}
}

// Update implements Service. Every program is tried; the error names each
// one that failed.
func (s *service) Update(ctx context.Context, names []string, force bool) ([]Result, error) {
	names, err := s.orInstalled(names)
	if err != nil {
		return nil, err
	}
	index, err := s.ports.Hub.Index(ctx)
	if err != nil {
		return nil, err
	}
	var results []Result
	var failures []error
	for _, name := range names {
		result, err := s.updateOne(ctx, index, name, force)
		if err != nil {
			failures = append(failures, fmt.Errorf("%s: %w", Printable(name), err))
		}
		results = append(results, result)
	}
	return results, errors.Join(failures...)
}

// orInstalled is the names given, or every installed program when none is.
func (s *service) orInstalled(names []string) ([]string, error) {
	if len(names) > 0 {
		return names, nil
	}
	return s.ports.State.Names()
}

// updateOne updates one program; being up to date already is a result, not
// an error.
func (s *service) updateOne(ctx context.Context, index proto.Index, name string, force bool) (Result, error) {
	if !manifest.ValidName(name) {
		return Result{Name: name, Outcome: OutcomeFailed}, manifest.ErrName
	}
	result, err := s.installFrom(ctx, index, name, force)
	if errors.Is(err, ErrNotNewer) {
		record, _, _ := s.ports.State.Load(name)
		return Result{Name: name, Version: record.Version, Outcome: OutcomeCurrent}, nil
	}
	if err != nil {
		return Result{Name: name, Outcome: OutcomeFailed}, err
	}
	return result, nil
}

// Verify implements Service: the recorded manifest must still carry a
// trusted signature, and the installed file must still be those bytes.
func (s *service) Verify(_ context.Context, name string) (Result, error) {
	if !manifest.ValidName(name) {
		return Result{}, manifest.ErrName
	}
	record, found, err := s.ports.State.Load(name)
	if err != nil {
		return Result{}, err
	}
	if !found || record.Name != name {
		return Result{}, ErrNotInstalled
	}
	if err := s.verifyRecord(record); err != nil {
		return Result{}, err
	}
	return Result{Name: name, Version: record.Version, Outcome: OutcomeVerified}, nil
}

// verifyRecord checks a record's signature and the installed file against it.
func (s *service) verifyRecord(record Record) error {
	signature, err := keys.DecodeSignature(record.Signature)
	if err != nil {
		return trust.ErrBadSignature
	}
	if err := trust.Check(s.ports.Ring, record.Manifest, record.KeyID, signature); err != nil {
		return err
	}
	n, sum, err := s.ports.Files.Digest(record.Name)
	if err != nil {
		return err
	}
	return manifest.CheckPayload(record.Manifest, n, sum)
}
