// SPDX-License-Identifier: MIT

// Package e2e runs the release hub end to end: the publisher's core against
// the real hub on a loopback socket, and the board's core installing from
// it into temporary directories.
package e2e

import (
	"context"
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
	"mattmierzwinski.com/rio/tools/relhub/test/harness"
)

var ctx = context.Background()

func TestPublishListInstallUpdateAndRefuseADowngrade(t *testing.T) {
	w := harness.New(t, harness.Options{})
	first := w.MustPublish("editor", "1.1.1798000000", "A text editor", []byte("editor, first build"))
	w.MustPublish("shell", "1.1.1798000000", "The shell", []byte("shell, first build"))

	t.Run("the page lists what was published", func(t *testing.T) { pageLists(t, w) })
	t.Run("the index carries the publisher's signature", func(t *testing.T) { indexCarries(t, w, first) })
	t.Run("the artifact is served with its length and digest", func(t *testing.T) { downloadMatches(t, w, first) })
	t.Run("the board lists, installs and verifies", func(t *testing.T) { installs(t, w) })
	t.Run("the board updates to a newer release", func(t *testing.T) { updates(t, w) })
	t.Run("the board refuses a downgrade", func(t *testing.T) { refusesDowngrade(t, w, first) })
}

func pageLists(t *testing.T, w *harness.World) {
	status, page, _ := w.Get("/")
	if status != 200 {
		t.Fatalf("GET /: %d", status)
	}
	for _, want := range []string{`<a href="/p/editor">editor</a>`, "A text editor", "1.1.1798000000", `<a href="/p/shell">shell</a>`} {
		if !strings.Contains(page, want) {
			t.Errorf("the release page lacks %q", want)
		}
	}
	if _, versions, _ := w.Get("/p/editor"); !strings.Contains(versions, `href="/dl/editor/1.1.1798000000/riscv64"`) {
		t.Error("the program page does not link the artifact")
	}
}

func indexCarries(t *testing.T, w *harness.World, published proto.Release) {
	_, text, _ := w.Get(proto.PathIndex)
	var index proto.Index
	if err := json.Unmarshal([]byte(text), &index); err != nil {
		t.Fatal(err)
	}
	if len(index.Programs) != 2 || index.Programs[0].Name != "editor" {
		t.Fatalf("index: %+v", index)
	}
	listed := index.Programs[0].Releases[0]
	if listed.Signature != published.Signature || listed.SHA256 != published.SHA256 || listed.KeyID != published.KeyID || listed.Published == 0 {
		t.Fatalf("listed %+v, published %+v", listed, published)
	}
}

func downloadMatches(t *testing.T, w *harness.World, published proto.Release) {
	status, body, header := w.Get(proto.DownloadPath(published.Manifest))
	if status != 200 || body != "editor, first build" || header.Get(proto.HeaderDigest) != published.SHA256 || header.Get("Content-Length") != "19" {
		t.Fatalf("got %d %q %v", status, body, header)
	}
}

func installs(t *testing.T, w *harness.World) {
	rows, err := w.Board.List(ctx)
	if err != nil || len(rows) != 2 || rows[0].Available != "1.1.1798000000" || rows[0].Installed != "" {
		t.Fatalf("list before: %+v, %v", rows, err)
	}
	result, err := w.Board.Install(ctx, "editor", false)
	if err != nil || result.Outcome != client.OutcomeInstalled {
		t.Fatalf("install: %+v, %v", result, err)
	}
	info, err := os.Stat(filepath.Join(w.BoardRoot, "editor"))
	if err != nil || info.Mode().Perm() != 0o755 || w.Installed("editor") != "editor, first build" {
		t.Fatalf("installed file: %v, %v, %q", info, err, w.Installed("editor"))
	}
	if verified, err := w.Board.Verify(ctx, "editor"); err != nil || verified.Outcome != client.OutcomeVerified {
		t.Fatalf("verify: %+v, %v", verified, err)
	}
	if rows, _ := w.Board.List(ctx); rows[0].Installed != "1.1.1798000000" {
		t.Fatalf("list after: %+v", rows)
	}
}

func updates(t *testing.T, w *harness.World) {
	if results, err := w.Board.Update(ctx, nil, false); err != nil || results[0].Outcome != client.OutcomeCurrent {
		t.Fatalf("update with nothing new: %+v, %v", results, err)
	}
	w.MustPublish("editor", "1.1.1798000500", "A text editor", []byte("editor, second build"))
	results, err := w.Board.Update(ctx, nil, false)
	if err != nil || len(results) != 1 || results[0].Outcome != client.OutcomeUpdated || results[0].Previous != "1.1.1798000000" {
		t.Fatalf("update: %+v, %v", results, err)
	}
	if w.Installed("editor") != "editor, second build" || w.Installed("editor.prev") != "editor, first build" {
		t.Fatalf("installed %q, previous %q", w.Installed("editor"), w.Installed("editor.prev"))
	}
}

// A hub that has gone back to offering only the first build: genuine,
// correctly signed, and older than what the board runs.
func refusesDowngrade(t *testing.T, w *harness.World, first proto.Release) {
	liar, address := harness.NewLiar(t)
	liar.Offer("editor", first, []byte("editor, first build"))
	board := w.BoardFor(address)
	if _, err := board.Install(ctx, "editor", false); !errors.Is(err, client.ErrNotNewer) {
		t.Fatalf("install of an older release: %v", err)
	}
	if results, err := board.Update(ctx, nil, false); err != nil || results[0].Outcome != client.OutcomeCurrent {
		t.Fatalf("update against an older hub: %+v, %v", results, err)
	}
	if w.Installed("editor") != "editor, second build" {
		t.Fatal("the board was downgraded")
	}
	if result, err := board.Install(ctx, "editor", true); err != nil || result.Version != first.Version || w.Installed("editor") != "editor, first build" {
		t.Fatalf("a forced downgrade: %+v, %v", result, err)
	}
}

func TestAReleaseIsImmutable(t *testing.T) {
	w := harness.New(t, harness.Options{})
	w.MustPublish("editor", "1.1.5", "A text editor", []byte("the first bytes"))
	_, err := w.Publish("editor", "1.1.5", "A text editor", []byte("other bytes"))
	if err == nil || !strings.Contains(err.Error(), "409") {
		t.Fatalf("republishing: %v", err)
	}
	if _, body, _ := w.Get("/dl/editor/1.1.5/riscv64"); body != "the first bytes" {
		t.Fatalf("the release changed: %q", body)
	}
}
