// SPDX-License-Identifier: MIT

package client

import (
	"context"
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
)

var ctx = context.Background()

func TestInstall(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("old editor"))
	w.offer("editor", "1.1.6", []byte("the editor"))
	result := w.mustInstall(t, "editor")
	if result.Version != "1.1.6" || result.Outcome != OutcomeInstalled || string(w.files.installed["editor"]) != "the editor" {
		t.Fatalf("result %+v, installed %q", result, w.files.installed["editor"])
	}
	record := w.state.records["editor"]
	if record.Version != "1.1.6" || record.Installed != 1798000000 || record.Signature == "" {
		t.Fatalf("record: %+v", record)
	}
}

func TestInstallPicksThisMachinesTarget(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("riscv editor"))
	w.list("editor", signed(w.private, "editor", "1.1.9", "amd64", []byte("amd64 editor")))
	if result := w.mustInstall(t, "editor"); result.Version != "1.1.5" {
		t.Fatalf("installed %s", result.Version)
	}
}

func TestInstallRefusesWhatTheHubDoesNotHave(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("x"))
	w.refused(t, "shell", ErrNoRelease)
	w.refused(t, "../editor", manifest.ErrName)
	w.hub.err = errors.New("connection refused")
	if _, err := w.service.Install(ctx, "editor", false); err == nil {
		t.Fatal("an unreachable hub was not an error")
	}
}

func TestInstallRefusesATamperedArtifact(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("the editor"))
	w.hub.bodies["editor/1.1.5"] = []byte("the edit0r")
	w.refused(t, "editor", manifest.ErrDigestMismatch)
	w.hub.bodies["editor/1.1.5"] = []byte("the editor and a trailer")
	w.refused(t, "editor", manifest.ErrSizeMismatch)
	w.hub.bodies["editor/1.1.5"] = []byte("the")
	w.refused(t, "editor", manifest.ErrSizeMismatch)
	if w.files.discarded != 3 || len(w.state.records) != 0 {
		t.Fatalf("discarded %d, records %d", w.files.discarded, len(w.state.records))
	}
}

// The hub rewrites one signed field at a time; each rewrite is refused
// before anything is downloaded.
func TestInstallRefusesATamperedIndex(t *testing.T) {
	rewrites := map[string]func(*proto.Release){
		"version": func(r *proto.Release) { r.Version = "1.1.9" },
		"sha256":  func(r *proto.Release) { r.SHA256 = strings.Repeat("0", 64) },
		"size":    func(r *proto.Release) { r.Size++ },
		"sig":     func(r *proto.Release) { r.Signature = "AAAA" },
		"no sig":  func(r *proto.Release) { r.Signature = "" },
	}
	for name, rewrite := range rewrites {
		w := newWorld()
		w.offer("editor", "1.1.5", []byte("the editor"))
		rewrite(&w.hub.index.Programs[0].Releases[0])
		w.refused(t, "editor", trust.ErrBadSignature)
		if w.hub.downloads != 0 {
			t.Errorf("%s: downloaded before the signature was checked", name)
		}
	}
}

func TestInstallRefusesAnUntrustedPublisher(t *testing.T) {
	w := newWorld()
	body := []byte("a stranger's editor")
	w.list("editor", signed(signer(9), "editor", "1.1.5", "riscv64", body))
	w.hub.bodies["editor/1.1.5"] = body
	w.refused(t, "editor", trust.ErrUntrustedKey)
}

// A genuine, correctly signed release of another program or for another
// machine, presented as this one.
func TestInstallRefusesAnotherProgramsRelease(t *testing.T) {
	w := newWorld()
	w.list("editor", signed(w.private, "shell", "1.1.5", "riscv64", []byte("the shell")))
	w.refused(t, "editor", ErrForeignRelease)

	w = newWorld()
	foreign := signed(w.private, "editor", "1.1.5", "amd64", []byte("amd64 editor"))
	foreign.Target = "riscv64"
	w.list("editor", foreign)
	w.refused(t, "editor", trust.ErrBadSignature)
}

func TestInstallRefusesARollback(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.6", []byte("new editor"))
	w.mustInstall(t, "editor")
	old := signed(w.private, "editor", "1.1.5", "riscv64", []byte("old editor"))
	w.hub.index = proto.Index{Programs: []proto.Program{{Name: "editor", Releases: []proto.Release{old}}}}
	w.hub.bodies["editor/1.1.5"] = []byte("old editor")
	w.refused(t, "editor", ErrNotNewer)
	w.hub.index = proto.Index{}
	w.offer("editor", "1.1.6", []byte("new editor"))
	w.refused(t, "editor", ErrNotNewer)
}

func TestForceInstallsAnOlderVersion(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.6", []byte("new editor"))
	w.mustInstall(t, "editor")
	w.hub.index = proto.Index{}
	w.offer("editor", "1.1.5", []byte("old editor"))
	result, err := w.service.Install(ctx, "editor", true)
	if err != nil || result.Version != "1.1.5" || result.Previous != "1.1.6" || string(w.files.previous["editor"]) != "new editor" {
		t.Fatalf("result %+v, %v", result, err)
	}
}

// Force lifts the version rule and nothing else.
func TestForceDoesNotLiftTheSignature(t *testing.T) {
	w := newWorld()
	w.list("editor", signed(signer(9), "editor", "1.1.5", "riscv64", []byte("x")))
	if _, err := w.service.Install(ctx, "editor", true); !errors.Is(err, trust.ErrUntrustedKey) {
		t.Fatalf("got %v", err)
	}
}

func TestAFailedStepLeavesTheOldProgram(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("old editor"))
	w.mustInstall(t, "editor")
	w.offer("editor", "1.1.6", []byte("new editor"))
	delete(w.hub.bodies, "editor/1.1.6")
	if _, err := w.service.Install(ctx, "editor", false); err == nil {
		t.Fatal("a failed download was not an error")
	}
	w.files.failStage = errors.New("disk full")
	if _, err := w.service.Install(ctx, "editor", false); err == nil {
		t.Fatal("a failed stage was not an error")
	}
	if string(w.files.installed["editor"]) != "old editor" || w.state.records["editor"].Version != "1.1.5" {
		t.Fatal("a failed update changed the installed program or its record")
	}
}

func TestACorruptRecordFailsClosed(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("the editor"))
	w.state.records["editor"] = Record{Manifest: manifest.Manifest{Name: "editor", Version: "garbage"}}
	w.refused(t, "editor", manifest.ErrVersion)
	w.state.err = errors.New("state unreadable")
	if _, err := w.service.Install(ctx, "editor", false); err == nil {
		t.Fatal("unreadable state was treated as nothing installed")
	}
}

func TestUpdate(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("old editor"))
	w.offer("shell", "1.1.5", []byte("the shell"))
	w.mustInstall(t, "editor")
	w.mustInstall(t, "shell")
	w.offer("editor", "1.1.6", []byte("new editor"))
	results, err := w.service.Update(ctx, nil, false)
	if err != nil || len(results) != 2 {
		t.Fatalf("results %+v, %v", results, err)
	}
	if results[0].Outcome != OutcomeUpdated || results[0].Previous != "1.1.5" || results[0].Version != "1.1.6" {
		t.Fatalf("editor: %+v", results[0])
	}
	if results[1].Outcome != OutcomeCurrent || results[1].Version != "1.1.5" {
		t.Fatalf("shell: %+v", results[1])
	}
	if string(w.files.previous["editor"]) != "old editor" {
		t.Fatal("the replaced program was not kept")
	}
}

func TestUpdateReportsEachFailureAndGoesOn(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("the editor"))
	results, err := w.service.Update(ctx, []string{"ghost", "../x", "editor"}, false)
	if !errors.Is(err, ErrNoRelease) || !errors.Is(err, manifest.ErrName) || !strings.Contains(err.Error(), "ghost") {
		t.Fatalf("got %v", err)
	}
	if len(results) != 3 || results[0].Outcome != OutcomeFailed || results[2].Outcome != OutcomeInstalled {
		t.Fatalf("results: %+v", results)
	}
	w.hub.err = errors.New("unreachable")
	if _, err := w.service.Update(ctx, nil, false); err == nil {
		t.Fatal("an unreachable hub was not an error")
	}
}

func TestVerify(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("the editor"))
	w.mustInstall(t, "editor")
	result, err := w.service.Verify(ctx, "editor")
	if err != nil || result.Outcome != OutcomeVerified || result.Version != "1.1.5" {
		t.Fatalf("got %+v, %v", result, err)
	}
}

func TestVerifyRefuses(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("the editor"))
	w.mustInstall(t, "editor")
	if _, err := w.service.Verify(ctx, "shell"); !errors.Is(err, ErrNotInstalled) {
		t.Errorf("not installed: got %v", err)
	}
	if _, err := w.service.Verify(ctx, "/etc/passwd"); !errors.Is(err, manifest.ErrName) {
		t.Errorf("bad name: got %v", err)
	}
	w.files.installed["editor"] = []byte("the edit0r")
	if _, err := w.service.Verify(ctx, "editor"); !errors.Is(err, manifest.ErrDigestMismatch) {
		t.Errorf("changed file: got %v", err)
	}
	record := w.state.records["editor"]
	record.Version = "9.9.9"
	w.state.records["editor"] = record
	if _, err := w.service.Verify(ctx, "editor"); !errors.Is(err, trust.ErrBadSignature) {
		t.Errorf("changed record: got %v", err)
	}
	record.Signature = "!"
	w.state.records["editor"] = record
	if _, err := w.service.Verify(ctx, "editor"); !errors.Is(err, trust.ErrBadSignature) {
		t.Errorf("broken signature: got %v", err)
	}
}

func TestList(t *testing.T) {
	w := newWorld()
	w.offer("editor", "1.1.5", []byte("the editor"))
	w.offer("shell", "1.1.2", []byte("the shell"))
	w.mustInstall(t, "editor")
	w.offer("editor", "1.1.6", []byte("new editor"))
	rows, err := w.service.List(ctx)
	if err != nil || len(rows) != 2 {
		t.Fatalf("rows %+v, %v", rows, err)
	}
	if rows[0].Name != "editor" || rows[0].Available != "1.1.6" || rows[0].Installed != "1.1.5" || rows[1].Installed != "" {
		t.Fatalf("rows: %+v", rows)
	}
	w.hub.err = errors.New("unreachable")
	if _, err := w.service.List(ctx); err == nil {
		t.Fatal("an unreachable hub was not an error")
	}
}
