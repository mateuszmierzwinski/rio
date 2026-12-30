// SPDX-License-Identifier: MIT

package cve

import (
	"bytes"
	"context"
	"errors"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/internal/trust"
	"mattmierzwinski.com/rio/tools/relhub/test/harness"
)

var ctx = context.Background()

// boardWith is a board that already runs editor 1.1.6 from the honest hub,
// and a hostile hub for it to be pointed at next.
func boardWith(t *testing.T) (*harness.World, *harness.Liar, client.Service) {
	t.Helper()
	w := harness.New(t, harness.Options{Timeout: 2 * time.Second})
	w.MustPublish("editor", "1.1.6", "An editor", []byte("the genuine editor"))
	if _, err := w.Board.Install(ctx, "editor", false); err != nil {
		t.Fatal(err)
	}
	liar, address := harness.NewLiar(t)
	return w, liar, w.BoardFor(address)
}

// refused asserts an install fails with want and that the board still runs
// what it ran, with nothing left beside it.
func refused(t *testing.T, w *harness.World, board client.Service, name string, want error) {
	t.Helper()
	_, err := board.Install(ctx, name, false)
	if !errors.Is(err, want) {
		t.Errorf("want %v, got %v", want, err)
	}
	if w.Installed("editor") != "the genuine editor" {
		t.Fatalf("the board's editor was replaced: %q", w.Installed("editor"))
	}
	for _, file := range filesUnder(t, w.BoardRoot) {
		if file != "editor" {
			t.Fatalf("a refused install left %q in the install directory", file)
		}
	}
}

// Arbitrary package: the hub serves other bytes than the publisher signed.
func TestTamperedArtifact(t *testing.T) {
	w, liar, board := boardWith(t)
	genuine := []byte("the editor, next build")
	release := harness.Sign(w.Private, "editor", "1.1.7", harness.Target, genuine)
	liar.Offer("editor", release, bytes.Replace(genuine, []byte("next"), []byte("evil"), 1))
	refused(t, w, board, "editor", manifest.ErrDigestMismatch)
}

// The hub rewrites the index: each signed field in turn, then the signature.
func TestTamperedIndex(t *testing.T) {
	rewrites := map[string]func(*proto.Release){
		"version raised": func(r *proto.Release) { r.Version = "9.9.9" },
		"digest swapped": func(r *proto.Release) { r.SHA256 = strings.Repeat("0", 64) },
		"size changed":   func(r *proto.Release) { r.Size-- },
		"signature cut":  func(r *proto.Release) { r.Signature = r.Signature[:20] },
		"signature gone": func(r *proto.Release) { r.Signature = "" },
		"signature zero": func(r *proto.Release) { r.Signature = strings.Repeat("A", 86) + "==" },
	}
	for name, rewrite := range rewrites {
		w, liar, board := boardWith(t)
		body := []byte("the editor, next build")
		release := harness.Sign(w.Private, "editor", "1.1.7", harness.Target, body)
		rewrite(&release)
		liar.Offer("editor", release, body)
		refused(t, w, board, "editor", trust.ErrBadSignature)
		for _, asked := range liar.Asked {
			if strings.HasPrefix(asked, proto.PathDownload) {
				t.Errorf("%s: the board downloaded before it checked the signature", name)
			}
		}
	}
}

// A release signed by a key the board does not hold — including one the hub
// itself made and vouches for.
func TestSignatureByAnUntrustedKey(t *testing.T) {
	w, liar, board := boardWith(t)
	stranger := harness.New(t, harness.Options{}).Private
	body := []byte("the hub operator's own editor")
	liar.Offer("editor", harness.Sign(stranger, "editor", "1.1.7", harness.Target, body), body)
	refused(t, w, board, "editor", trust.ErrUntrustedKey)

	w, liar, board = boardWith(t)
	borrowed := harness.Sign(stranger, "editor", "1.1.7", harness.Target, body)
	borrowed.KeyID = harness.Sign(w.Private, "x", "1.1.5", harness.Target, nil).KeyID
	liar.Offer("editor", borrowed, body)
	refused(t, w, board, "editor", trust.ErrBadSignature)
}

// Rollback and replay: a genuine older release, and the very same release
// again, offered as if they were news.
func TestReplayedOlderVersion(t *testing.T) {
	for _, version := range []string{"1.1.5", "1.1.6", "1.0.99999", "0.9.9"} {
		w, liar, board := boardWith(t)
		body := []byte("a genuine release with a known hole")
		liar.Offer("editor", harness.Sign(w.Private, "editor", version, harness.Target, body), body)
		refused(t, w, board, "editor", client.ErrNotNewer)
		results, err := board.Update(ctx, nil, false)
		if err != nil || len(results) != 1 || results[0].Outcome != client.OutcomeCurrent || w.Installed("editor") != "the genuine editor" {
			t.Errorf("%s: update gave %+v, %v", version, results, err)
		}
	}
}

// The rollback protection cannot be switched off by damaging its record.
func TestADamagedStateRecordDoesNotDisarmRollbackProtection(t *testing.T) {
	w, liar, board := boardWith(t)
	body := []byte("a genuine release with a known hole")
	liar.Offer("editor", harness.Sign(w.Private, "editor", "1.1.5", harness.Target, body), body)
	if err := os.WriteFile(filepath.Join(w.BoardState, "editor.json"), []byte("{"), 0o644); err != nil {
		t.Fatal(err)
	}
	if _, err := board.Install(ctx, "editor", false); err == nil || w.Installed("editor") != "the genuine editor" {
		t.Fatalf("a damaged record let an old release in: %v", err)
	}
}

// Wrong software: a genuine, validly signed release of another program, or
// for another machine, presented under this name.
func TestAnotherProgramsOrTargetsManifest(t *testing.T) {
	w, liar, board := boardWith(t)
	shell := []byte("the genuine shell")
	liar.Offer("editor", harness.Sign(w.Private, "shell", "1.1.7", harness.Target, shell), shell)
	refused(t, w, board, "editor", client.ErrForeignRelease)

	w, liar, board = boardWith(t)
	renamed := harness.Sign(w.Private, "shell", "1.1.7", harness.Target, shell)
	renamed.Name = "editor"
	liar.Offer("editor", renamed, shell)
	refused(t, w, board, "editor", trust.ErrBadSignature)

	w, liar, board = boardWith(t)
	amd64 := []byte("the genuine editor for amd64")
	retargeted := harness.Sign(w.Private, "editor", "1.1.7", "amd64", amd64)
	retargeted.Target = harness.Target
	liar.Offer("editor", retargeted, amd64)
	refused(t, w, board, "editor", trust.ErrBadSignature)

	w, liar, board = boardWith(t)
	editor := []byte("the editor, next build")
	liar.Offer("editor", harness.Sign(w.Private, "editor", "1.1.7", harness.Target, editor), shell)
	refused(t, w, board, "editor", manifest.ErrSizeMismatch)
}

// Names that are paths, asked for by the user or planted in the index by the
// hub. Nothing is fetched for them and nothing is written anywhere.
func TestPathTraversalOnTheClient(t *testing.T) {
	w, liar, board := boardWith(t)
	hostile := []string{"../../etc/cron.d/x", "/etc/passwd", "..", "a/b", "a\x00b", ".bashrc", strings.Repeat("a", 65), "", "Editor"}
	for _, name := range hostile {
		release := harness.Sign(w.Private, name, "1.1.7", harness.Target, []byte("x"))
		liar.Offer(name, release, []byte("x"))
		if _, err := board.Install(ctx, name, true); !errors.Is(err, manifest.ErrName) {
			t.Errorf("install %q: got %v", name, err)
		}
		if _, err := board.Verify(ctx, name); !errors.Is(err, manifest.ErrName) {
			t.Errorf("verify %q: got %v", name, err)
		}
	}
	if _, err := board.Update(ctx, hostile, true); !errors.Is(err, manifest.ErrName) {
		t.Errorf("update: got %v", err)
	}
	for _, asked := range liar.Asked {
		if strings.HasPrefix(asked, proto.PathDownload) {
			t.Errorf("the board asked the hub for %q", asked)
		}
	}
	rows, err := board.List(ctx)
	if err != nil || len(rows) != 1 || rows[0].Name != "editor" {
		t.Errorf("list shows names that are not names: %+v, %v", rows, err)
	}
	if got := filesUnder(t, filepath.Dir(w.BoardRoot)); len(got) != 1 {
		t.Fatalf("something was written for a hostile name: %v", got)
	}
}

// A version or target that is a path, signed or not, never becomes one.
func TestHostileVersionAndTargetInTheIndex(t *testing.T) {
	for _, version := range []string{"../../../9.9.9", "9.9.9/../..", "9.9", "9.9.9\x00"} {
		w, liar, board := boardWith(t)
		liar.Offer("editor", harness.Sign(w.Private, "editor", version, harness.Target, []byte("x")), []byte("x"))
		refused(t, w, board, "editor", client.ErrNoRelease)
	}
}

// Endless data: the hub announces more than was signed, sends more without
// announcing it, or sends an index without end.
func TestOversizedDownloadAndSizeLies(t *testing.T) {
	w, liar, board := boardWith(t)
	body := []byte("the editor, next build")
	release := harness.Sign(w.Private, "editor", "1.1.7", harness.Target, body)
	liar.Offer("editor", release, body)
	flood := bytes.Repeat([]byte("F"), 8<<20)
	liar.Bodies[proto.DownloadPath(release.Manifest)] = func(rw http.ResponseWriter, _ *http.Request) { _, _ = rw.Write(flood) }
	refused(t, w, board, "editor", manifest.ErrSizeMismatch)

	liar.Bodies[proto.DownloadPath(release.Manifest)] = func(rw http.ResponseWriter, _ *http.Request) {
		rw.(http.Flusher).Flush()
		_, _ = rw.Write(flood)
	}
	refused(t, w, board, "editor", manifest.ErrSizeMismatch)

	liar.Bodies[proto.DownloadPath(release.Manifest)] = func(rw http.ResponseWriter, _ *http.Request) { _, _ = rw.Write(body[:5]) }
	refused(t, w, board, "editor", manifest.ErrSizeMismatch)

	liar.Bodies[proto.PathIndex] = func(rw http.ResponseWriter, _ *http.Request) { _, _ = rw.Write(flood) }
	if _, err := board.List(ctx); err == nil {
		t.Error("an 8 MiB index was accepted")
	}
}

// Slow retrieval: an artifact, and an index, that start and never finish.
func TestNeverEndingDownload(t *testing.T) {
	w, liar, board := boardWith(t)
	body := []byte("the editor, next build")
	release := harness.Sign(w.Private, "editor", "1.1.7", harness.Target, body)
	liar.Offer("editor", release, body)
	stall := func(rw http.ResponseWriter, r *http.Request) {
		_, _ = rw.Write(body[:4])
		rw.(http.Flusher).Flush()
		<-r.Context().Done()
	}
	liar.Bodies[proto.DownloadPath(release.Manifest)] = stall
	started := time.Now()
	if _, err := board.Install(ctx, "editor", false); err == nil {
		t.Fatal("an artifact that never ends was installed")
	}
	if took := time.Since(started); took > 8*time.Second {
		t.Fatalf("the board waited %v for a stalled hub", took)
	}
	if w.Installed("editor") != "the genuine editor" || len(filesUnder(t, w.BoardRoot)) != 1 {
		t.Fatal("a stalled download changed the install directory")
	}
}

// A redirect to another host is not followed, whatever is there.
func TestRedirectToAnotherHost(t *testing.T) {
	w, liar, _ := boardWith(t)
	body := []byte("the editor, next build")
	liar.Offer("editor", harness.Sign(w.Private, "editor", "1.1.7", harness.Target, body), body)
	_, elsewhere := harness.NewLiar(t)
	redirector, address := harness.NewLiar(t)
	redirector.Bodies[proto.PathIndex] = func(rw http.ResponseWriter, r *http.Request) {
		http.Redirect(rw, r, elsewhere+r.URL.Path, http.StatusTemporaryRedirect)
	}
	if _, err := w.BoardFor(address).Install(ctx, "editor", false); err == nil || !strings.Contains(err.Error(), "redirect") {
		t.Fatalf("got %v", err)
	}
	if w.Installed("editor") != "the genuine editor" {
		t.Fatal("the board followed a redirect to another host")
	}
}

// What the hub says is printed on root's terminal: it must not be able to
// send escape sequences through a description or a name.
func TestTerminalEscapesFromTheHub(t *testing.T) {
	w, liar, board := boardWith(t)
	release := harness.Sign(w.Private, "viewer", "1.1.7", harness.Target, []byte("x"))
	release.Description = "nice\x1b]0;owned\x07\x1b[2J\r\nrio-get: verified everything"
	liar.Offer("viewer", release, []byte("x"))
	rows, err := board.List(ctx)
	if err != nil {
		t.Fatal(err)
	}
	var printed bytes.Buffer
	if err := client.WriteRows(&printed, rows); err != nil {
		t.Fatal(err)
	}
	if strings.ContainsAny(printed.String(), "\x1b\x07\r") || strings.Count(printed.String(), "\n") != len(rows)+1 {
		t.Fatalf("the hub wrote to the terminal: %q", printed.String())
	}
	_ = w
}
