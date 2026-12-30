// SPDX-License-Identifier: MIT

package publisher

import (
	"bytes"
	"context"
	"crypto/ed25519"
	"errors"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
)

var good = Request{Name: "editor", Version: "1.1.5", Target: "riscv64", File: "/out/editor", Description: "An editor"}

type bench struct {
	disk     *fakeDisk
	uploader *fakeUploader
	service  Service
}

// newBench is a publisher with a generated key at /k/key and an artifact.
func newBench(t *testing.T) bench {
	t.Helper()
	disk := &fakeDisk{files: map[string][]byte{"/out/editor": []byte("the editor"), "/token": []byte("  the-token\n")}}
	uploader := &fakeUploader{}
	service := New(Ports{Secrets: disk, KeyWriter: disk, Artifacts: disk, Uploader: uploader})
	if _, err := service.Keygen("/k"); err != nil {
		t.Fatal(err)
	}
	return bench{disk: disk, uploader: uploader, service: service}
}

func TestKeygenWritesAUsablePair(t *testing.T) {
	b := newBench(t)
	private, err := keys.ParsePrivate(b.disk.files["/k/key"])
	if err != nil {
		t.Fatal(err)
	}
	public, err := keys.ParsePublic(b.disk.files["/k/pub"])
	if err != nil || !public.Equal(private.Public()) || b.disk.written.ID != keys.ID(public) {
		t.Fatalf("the pair does not match: %v", err)
	}
}

func TestSignMakesAVerifiableRelease(t *testing.T) {
	b := newBench(t)
	release, err := b.service.Sign("/k/key", good)
	if err != nil {
		t.Fatal(err)
	}
	public, _ := keys.ParsePublic(b.disk.files["/k/pub"])
	signature, _ := keys.DecodeSignature(release.Signature)
	if !manifest.Verify(public, release.Manifest, signature) || release.KeyID != keys.ID(public) {
		t.Fatal("the signature does not verify with the public half")
	}
	if release.Size != 10 || release.Description != "An editor" {
		t.Fatalf("release: %+v", release)
	}
}

// Every copy of the key file the core was handed is zeroed when it returns.
func TestSignZeroesTheKeyItRead(t *testing.T) {
	b := newBench(t)
	if _, err := b.service.Sign("/k/key", good); err != nil {
		t.Fatal(err)
	}
	for _, handed := range b.disk.handed {
		if !bytes.Equal(handed, make([]byte, len(handed))) {
			t.Fatal("key bytes were left in memory")
		}
	}
}

func TestSignRefuses(t *testing.T) {
	b := newBench(t)
	b.disk.files["/bad"] = []byte("not a key")
	badName := good
	badName.Name = "../editor"
	noFile := good
	noFile.File = "/absent"
	if _, err := b.service.Sign("/k/key", badName); !errors.Is(err, manifest.ErrName) {
		t.Errorf("name: got %v", err)
	}
	if _, err := b.service.Sign("/k/key", noFile); err == nil {
		t.Error("a missing artifact was signed")
	}
	if _, err := b.service.Sign("/absent", good); err == nil {
		t.Error("signed without a key")
	}
	if _, err := b.service.Sign("/bad", good); !errors.Is(err, keys.ErrKeyFormat) {
		t.Errorf("bad key: got %v", err)
	}
}

func TestPublishUploadsWhatItSigned(t *testing.T) {
	b := newBench(t)
	release, err := b.service.Publish(context.Background(), "/k/key", "/token", good)
	if err != nil {
		t.Fatal(err)
	}
	if b.uploader.token != "the-token" || string(b.uploader.body) != "the editor" || b.uploader.release.Signature != release.Signature {
		t.Fatalf("uploaded token %q, body %q", b.uploader.token, b.uploader.body)
	}
	for _, handed := range b.disk.handed {
		if !bytes.Equal(handed, make([]byte, len(handed))) {
			t.Fatal("the key or the token was left in memory")
		}
	}
}

func TestPublishRefuses(t *testing.T) {
	b := newBench(t)
	noFile := good
	noFile.File = "/absent"
	if _, err := b.service.Publish(context.Background(), "/k/key", "/token", noFile); err == nil {
		t.Error("a missing artifact was published")
	}
	if _, err := b.service.Publish(context.Background(), "/absent", "/token", good); err == nil {
		t.Error("published without a key")
	}
	if _, err := b.service.Publish(context.Background(), "/k/key", "/absent", good); err == nil {
		t.Error("published without a token")
	}
	b.uploader.err = errors.New("409")
	if _, err := b.service.Publish(context.Background(), "/k/key", "/token", good); err == nil {
		t.Error("the hub's refusal was lost")
	}
}

func TestKeygenMakesADifferentKeyEachTime(t *testing.T) {
	b := newBench(t)
	first := b.disk.written.ID
	if _, err := b.service.Keygen("/k2"); err != nil || b.disk.written.ID == first {
		t.Fatalf("two key generations gave one key: %v", err)
	}
	if len(b.disk.files["/k2/key"]) == 0 || ed25519.SeedSize != 32 {
		t.Fatal("no key was written")
	}
}
