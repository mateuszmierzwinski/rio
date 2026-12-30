// SPDX-License-Identifier: MIT

package hub

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// memStore is a Store in memory.
type memStore struct {
	releases map[string]proto.Release
	bodies   map[string][]byte
	staged   int
	fail     error
}

func newMemStore() *memStore {
	return &memStore{releases: map[string]proto.Release{}, bodies: map[string][]byte{}}
}

func keyOf(m manifest.Manifest) string { return m.Name + "/" + m.Version + "/" + m.Target }

func (s *memStore) Releases(context.Context) ([]proto.Release, error) {
	var all []proto.Release
	for _, release := range s.releases {
		all = append(all, release)
	}
	return all, s.fail
}

func (s *memStore) Exists(_ context.Context, wanted manifest.Manifest) (bool, error) {
	_, ok := s.releases[keyOf(wanted)]
	return ok, s.fail
}

func (s *memStore) Stage(context.Context) (Staged, error) {
	s.staged++
	return &memStaged{store: s}, nil
}

func (s *memStore) Open(_ context.Context, wanted manifest.Manifest) (io.ReadCloser, proto.Release, error) {
	release, ok := s.releases[keyOf(wanted)]
	if !ok {
		return nil, proto.Release{}, ErrNotFound
	}
	return io.NopCloser(bytes.NewReader(s.bodies[keyOf(wanted)])), release, nil
}

type memStaged struct {
	store     *memStore
	buffer    bytes.Buffer
	discarded bool
}

func (s *memStaged) Write(p []byte) (int, error) { return s.buffer.Write(p) }

func (s *memStaged) Commit(release proto.Release) error {
	s.store.releases[keyOf(release.Manifest)] = release
	s.store.bodies[keyOf(release.Manifest)] = s.buffer.Bytes()
	return nil
}

func (s *memStaged) Discard() error { s.discarded = true; return nil }

type fixedClock struct{}

func (fixedClock) Now() time.Time { return time.Unix(1798000000, 0) }

type fixture struct {
	store   *memStore
	service Service
	private ed25519.PrivateKey
	keyID   string
}

func newFixture() fixture {
	private := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{1}, ed25519.SeedSize))
	public := private.Public().(ed25519.PublicKey)
	store := newMemStore()
	return fixture{store: store, service: New(store, trust.NewRing(public), fixedClock{}, 1024), private: private, keyID: keys.ID(public)}
}

// submission is a correctly signed release of body.
func (f fixture) submission(name, version string, body []byte) Submission {
	sum := sha256.Sum256(body)
	m := manifest.Manifest{Name: name, Version: version, Target: "riscv64", SHA256: hex.EncodeToString(sum[:]), Size: int64(len(body))}
	return Submission{Manifest: m, Description: "a program", Signature: manifest.Sign(f.private, m), KeyID: f.keyID}
}

func (f fixture) publish(submission Submission, body []byte) error {
	_, err := f.service.Publish(context.Background(), submission, bytes.NewReader(body))
	return err
}

func TestPublishStores(t *testing.T) {
	f := newFixture()
	body := []byte("the program")
	release, err := f.service.Publish(context.Background(), f.submission("editor", "1.1.5", body), bytes.NewReader(body))
	if err != nil {
		t.Fatal(err)
	}
	if release.Published != 1798000000 || release.KeyID != f.keyID || release.Signature == "" {
		t.Fatalf("release: %+v", release)
	}
	if !bytes.Equal(f.store.bodies["editor/1.1.5/riscv64"], body) {
		t.Fatal("the stored bytes are not the published bytes")
	}
}

func TestPublishRefusesBeforeReading(t *testing.T) {
	f := newFixture()
	body := []byte("the program")
	good := f.submission("editor", "1.1.5", body)
	stranger := ed25519.NewKeyFromSeed(bytes.Repeat([]byte{2}, ed25519.SeedSize))
	cases := map[string]struct {
		spoil func(*Submission)
		want  error
	}{
		"name":        {func(s *Submission) { s.Manifest.Name = "../editor" }, manifest.ErrName},
		"version":     {func(s *Submission) { s.Manifest.Version = "1.1" }, manifest.ErrVersion},
		"description": {func(s *Submission) { s.Description = "a\nb" }, ErrDescription},
		"too large":   {func(s *Submission) { s.Manifest.Size = 1025 }, ErrTooLarge},
		"key":         {func(s *Submission) { s.KeyID = "0000000000000000" }, trust.ErrUntrustedKey},
		"signature":   {func(s *Submission) { s.Signature = manifest.Sign(stranger, s.Manifest) }, trust.ErrBadSignature},
		"resigned":    {func(s *Submission) { s.Manifest.Target = "amd64" }, trust.ErrBadSignature},
	}
	for name, c := range cases {
		submission := good
		c.spoil(&submission)
		if err := f.publish(submission, body); !errors.Is(err, c.want) {
			t.Errorf("%s: want %v, got %v", name, c.want, err)
		}
	}
	if f.store.staged != 0 {
		t.Fatalf("%d refused submissions reached the store", f.store.staged)
	}
}

func TestPublishRefusesBytesThatAreNotTheSignedOnes(t *testing.T) {
	f := newFixture()
	body := []byte("the program")
	submission := f.submission("editor", "1.1.5", body)
	cases := map[string]struct {
		body []byte
		want error
	}{
		"tampered": {[]byte("the progrom"), manifest.ErrDigestMismatch},
		"short":    {body[:5], manifest.ErrSizeMismatch},
		"long":     {append(append([]byte{}, body...), "and more"...), manifest.ErrSizeMismatch},
	}
	for name, c := range cases {
		if err := f.publish(submission, c.body); !errors.Is(err, c.want) {
			t.Errorf("%s: want %v, got %v", name, c.want, err)
		}
	}
	if len(f.store.releases) != 0 {
		t.Fatal("a mismatching artifact was committed")
	}
}

func TestPublishRefusesAnExistingVersion(t *testing.T) {
	f := newFixture()
	body := []byte("the program")
	if err := f.publish(f.submission("editor", "1.1.5", body), body); err != nil {
		t.Fatal(err)
	}
	if err := f.publish(f.submission("editor", "1.1.5", body), body); !errors.Is(err, ErrExists) {
		t.Fatalf("got %v", err)
	}
}

func TestPublishPassesStoreFailuresOn(t *testing.T) {
	f := newFixture()
	f.store.fail = errors.New("disk on fire")
	body := []byte("x")
	if err := f.publish(f.submission("editor", "1.1.5", body), body); err == nil || !strings.Contains(err.Error(), "fire") {
		t.Fatalf("got %v", err)
	}
	if _, err := f.service.Index(context.Background()); err == nil {
		t.Fatal("Index hid the store's failure")
	}
	if _, err := f.service.Program(context.Background(), "editor"); err == nil {
		t.Fatal("Program hid the store's failure")
	}
}

func TestIndexAndProgram(t *testing.T) {
	f := newFixture()
	for _, version := range []string{"1.1.5", "1.1.6"} {
		body := []byte("editor " + version)
		if err := f.publish(f.submission("editor", version, body), body); err != nil {
			t.Fatal(err)
		}
	}
	index, err := f.service.Index(context.Background())
	if err != nil || len(index.Programs) != 1 || index.Programs[0].Releases[0].Version != "1.1.6" {
		t.Fatalf("index: %+v, %v", index, err)
	}
	program, err := f.service.Program(context.Background(), "editor")
	if err != nil || len(program.Releases) != 2 {
		t.Fatalf("program: %+v, %v", program, err)
	}
	for _, missing := range []string{"shell", "../editor", ""} {
		if _, err := f.service.Program(context.Background(), missing); !errors.Is(err, ErrNotFound) {
			t.Errorf("%q: got %v", missing, err)
		}
	}
}

func TestOpen(t *testing.T) {
	f := newFixture()
	body := []byte("the program")
	submission := f.submission("editor", "1.1.5", body)
	if err := f.publish(submission, body); err != nil {
		t.Fatal(err)
	}
	reader, release, err := f.service.Open(context.Background(), manifest.Manifest{Name: "editor", Version: "1.1.5", Target: "riscv64"})
	if err != nil || release.SHA256 != submission.Manifest.SHA256 {
		t.Fatalf("got %+v, %v", release, err)
	}
	defer func() { _ = reader.Close() }()
	if got, _ := io.ReadAll(reader); !bytes.Equal(got, body) {
		t.Fatal("the served bytes are not the published bytes")
	}
}

func TestOpenNeverPassesABadPathToTheStore(t *testing.T) {
	f := newFixture()
	bad := []manifest.Manifest{
		{Name: "..", Version: "1.1.5", Target: "riscv64"},
		{Name: "editor", Version: "../../etc", Target: "riscv64"},
		{Name: "editor", Version: "1.1.5", Target: "/etc/passwd"},
		{Name: "editor", Version: "1.1.6", Target: "riscv64"},
	}
	for _, wanted := range bad {
		if _, _, err := f.service.Open(context.Background(), wanted); !errors.Is(err, ErrNotFound) {
			t.Errorf("%+v: got %v", wanted, err)
		}
	}
}
