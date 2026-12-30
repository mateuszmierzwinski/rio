// SPDX-License-Identifier: MIT

package client

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"slices"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

// fakeHub serves an index and bodies by "name/version"; either can lie.
type fakeHub struct {
	index     proto.Index
	bodies    map[string][]byte
	err       error
	downloads int
}

func (h *fakeHub) Index(context.Context) (proto.Index, error) { return h.index, h.err }

func (h *fakeHub) Download(_ context.Context, wanted manifest.Manifest, w io.Writer) (int64, error) {
	h.downloads++
	body, ok := h.bodies[wanted.Name+"/"+wanted.Version]
	if !ok {
		return 0, errors.New("404")
	}
	return io.Copy(w, io.LimitReader(bytes.NewReader(body), wanted.Size+1))
}

// fakeFiles is the install directory in memory.
type fakeFiles struct {
	installed map[string][]byte
	previous  map[string][]byte
	discarded int
	failStage error
}

func (f *fakeFiles) Stage(name string) (Staged, error) {
	return &fakeStaged{files: f, name: name}, f.failStage
}

func (f *fakeFiles) Digest(name string) (int64, []byte, error) {
	body, ok := f.installed[name]
	if !ok {
		return 0, nil, errors.New("no such file")
	}
	sum := sha256.Sum256(body)
	return int64(len(body)), sum[:], nil
}

type fakeStaged struct {
	files     *fakeFiles
	name      string
	buffer    bytes.Buffer
	committed bool
}

func (s *fakeStaged) Write(p []byte) (int, error) { return s.buffer.Write(p) }

func (s *fakeStaged) Commit() error {
	if old, ok := s.files.installed[s.name]; ok {
		s.files.previous[s.name] = old
	}
	s.files.installed[s.name], s.committed = s.buffer.Bytes(), true
	return nil
}

func (s *fakeStaged) Discard() error {
	if !s.committed {
		s.files.discarded++
	}
	return nil
}

// fakeState is the state directory in memory.
type fakeState struct {
	records map[string]Record
	err     error
}

func (s *fakeState) Load(name string) (Record, bool, error) {
	record, ok := s.records[name]
	return record, ok, s.err
}

func (s *fakeState) Save(record Record) error {
	s.records[record.Name] = record
	return nil
}

func (s *fakeState) Names() ([]string, error) {
	var names []string
	for name := range s.records {
		names = append(names, name)
	}
	slices.Sort(names)
	return names, nil
}

type fixedClock struct{}

func (fixedClock) Now() time.Time { return time.Unix(1798000000, 0) }

// world is a board, a hub and a publisher.
type world struct {
	hub     *fakeHub
	files   *fakeFiles
	state   *fakeState
	service Service
	private ed25519.PrivateKey
}

func signer(seed byte) ed25519.PrivateKey {
	return ed25519.NewKeyFromSeed(bytes.Repeat([]byte{seed}, ed25519.SeedSize))
}

func newWorld() *world {
	private := signer(1)
	w := &world{
		hub:     &fakeHub{bodies: map[string][]byte{}},
		files:   &fakeFiles{installed: map[string][]byte{}, previous: map[string][]byte{}},
		state:   &fakeState{records: map[string]Record{}},
		private: private,
	}
	ring := trust.NewRing(private.Public().(ed25519.PublicKey))
	w.service = New(Ports{Hub: w.hub, Ring: ring, Files: w.files, State: w.state, Clock: fixedClock{}}, "riscv64")
	return w
}

// signed is a release of body signed by private.
func signed(private ed25519.PrivateKey, name, version, target string, body []byte) proto.Release {
	sum := sha256.Sum256(body)
	m := manifest.Manifest{Name: name, Version: version, Target: target, SHA256: hex.EncodeToString(sum[:]), Size: int64(len(body))}
	return proto.Release{
		Manifest:    m,
		Description: "a program",
		Signature:   keys.EncodeSignature(manifest.Sign(private, m)),
		KeyID:       keys.ID(private.Public().(ed25519.PublicKey)),
	}
}

// offer publishes body on the fake hub as the publisher would.
func (w *world) offer(name, version string, body []byte) proto.Release {
	release := signed(w.private, name, version, "riscv64", body)
	w.list(name, release)
	w.hub.bodies[name+"/"+version] = body
	return release
}

// list adds a release to the hub's index under a program name of the hub's choosing.
func (w *world) list(under string, release proto.Release) {
	for i := range w.hub.index.Programs {
		if w.hub.index.Programs[i].Name == under {
			w.hub.index.Programs[i].Releases = append(w.hub.index.Programs[i].Releases, release)
			return
		}
	}
	w.hub.index.Programs = append(w.hub.index.Programs, proto.Program{Name: under, Releases: []proto.Release{release}})
}

func (w *world) mustInstall(t *testing.T, name string) Result {
	t.Helper()
	result, err := w.service.Install(context.Background(), name, false)
	if err != nil {
		t.Fatal(err)
	}
	return result
}

// refused asserts that installing name fails with want and changes nothing.
func (w *world) refused(t *testing.T, name string, want error) {
	t.Helper()
	before, had := w.files.installed[name]
	_, err := w.service.Install(context.Background(), name, false)
	if !errors.Is(err, want) {
		t.Fatalf("want %v, got %v", want, err)
	}
	if after, has := w.files.installed[name]; has != had || !bytes.Equal(before, after) {
		t.Fatal("a refused release changed the installed program")
	}
}
