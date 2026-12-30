// SPDX-License-Identifier: MIT

package publisher

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"io"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

// service is relsign's core. It keeps its ports and no secret (Rule 22.1).
type service struct {
	ports Ports
}

// New is the core over its ports.
func New(ports Ports) Service {
	return &service{ports: ports}
}

// Keygen implements Service. The private key and its text form are zeroed
// once they are on disk.
func (s *service) Keygen(dir string) (KeyPair, error) {
	public, private, err := ed25519.GenerateKey(nil)
	if err != nil {
		return KeyPair{}, err
	}
	defer keys.Zero(private)
	text := keys.FormatPrivate(private)
	defer keys.Zero(text)
	return s.ports.KeyWriter.Write(dir, keys.ID(public), text, keys.FormatPublic(public))
}

// Sign implements Service.
func (s *service) Sign(keyPath string, request Request) (proto.Release, error) {
	artifact, err := s.ports.Artifacts.Open(request.File)
	if err != nil {
		return proto.Release{}, err
	}
	defer func() { _ = artifact.Close() }()
	return s.sign(keyPath, request, artifact)
}

// sign measures the artifact, then reads the key, signs and zeroes it. The
// artifact is measured first so that the key is in memory for as short a
// time as possible.
func (s *service) sign(keyPath string, request Request, artifact io.Reader) (proto.Release, error) {
	described, err := Describe(request, artifact)
	if err != nil {
		return proto.Release{}, err
	}
	private, err := s.privateKey(keyPath)
	if err != nil {
		return proto.Release{}, err
	}
	defer keys.Zero(private)
	return proto.Release{
		Manifest:    described,
		Description: request.Description,
		Signature:   keys.EncodeSignature(manifest.Sign(private, described)),
		KeyID:       keys.ID(private.Public().(ed25519.PublicKey)),
	}, nil
}

// privateKey reads and parses the key file; the file's bytes are zeroed here
// and the key is the caller's to zero.
func (s *service) privateKey(keyPath string) (ed25519.PrivateKey, error) {
	text, err := s.ports.Secrets.Read(keyPath)
	if err != nil {
		return nil, err
	}
	defer keys.Zero(text)
	return keys.ParsePrivate(text)
}

// Publish implements Service: sign, rewind the artifact, upload.
func (s *service) Publish(ctx context.Context, keyPath, tokenPath string, request Request) (proto.Release, error) {
	artifact, err := s.ports.Artifacts.Open(request.File)
	if err != nil {
		return proto.Release{}, err
	}
	defer func() { _ = artifact.Close() }()
	release, err := s.sign(keyPath, request, artifact)
	if err != nil {
		return proto.Release{}, err
	}
	if _, err := artifact.Seek(0, io.SeekStart); err != nil {
		return proto.Release{}, err
	}
	return release, s.upload(ctx, tokenPath, release, artifact)
}

// upload reads the token, uses it for the one request and zeroes it.
func (s *service) upload(ctx context.Context, tokenPath string, release proto.Release, artifact io.Reader) error {
	token, err := s.ports.Secrets.Read(tokenPath)
	if err != nil {
		return err
	}
	defer keys.Zero(token)
	return s.ports.Uploader.Publish(ctx, bytes.TrimSpace(token), release, artifact)
}
