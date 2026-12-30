// SPDX-License-Identifier: MIT

package hubhttp

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/manifest"
	"mattmierzwinski.com/rio/tools/relhub/internal/proto"
)

var ctx = context.Background()

// serve starts a hub that answers with handler and returns its address.
func serve(t *testing.T, handler http.HandlerFunc) string {
	t.Helper()
	server := httptest.NewServer(handler)
	t.Cleanup(server.Close)
	return server.URL
}

func options() Options { return Options{Timeout: 2 * time.Second, MaxIndex: 1024} }

func TestIndex(t *testing.T) {
	base := serve(t, func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != proto.PathIndex {
			http.NotFound(w, r)
			return
		}
		_ = json.NewEncoder(w).Encode(proto.Index{Programs: []proto.Program{{Name: "editor", Releases: []proto.Release{sample}}}})
	})
	hub, err := NewHub(base, options())
	if err != nil {
		t.Fatal(err)
	}
	index, err := hub.Index(ctx)
	if err != nil || index.Programs[0].Releases[0].Version != "1.1.5" {
		t.Fatalf("got %+v, %v", index, err)
	}
}

func TestIndexRefuses(t *testing.T) {
	cases := map[string]struct {
		handler http.HandlerFunc
		want    error
	}{
		"too large": {func(w http.ResponseWriter, _ *http.Request) { _, _ = w.Write(bytes.Repeat([]byte(" "), 1025)) }, ErrIndexTooLarge},
		"not json":  {func(w http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(w, "<html>") }, ErrIndexFormat},
		"status":    {func(w http.ResponseWriter, _ *http.Request) { http.Error(w, "no", http.StatusForbidden) }, ErrStatus},
	}
	for name, c := range cases {
		hub, _ := NewHub(serve(t, c.handler), options())
		if _, err := hub.Index(ctx); !errors.Is(err, c.want) {
			t.Errorf("%s: want %v, got %v", name, c.want, err)
		}
	}
}

func TestARedirectToAnotherHostIsRefused(t *testing.T) {
	elsewhere := serve(t, func(w http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(w, `{"programs":[]}`) })
	base := serve(t, func(w http.ResponseWriter, r *http.Request) {
		http.Redirect(w, r, elsewhere+r.URL.Path, http.StatusFound)
	})
	hub, _ := NewHub(base, options())
	if _, err := hub.Index(ctx); !errors.Is(err, ErrRedirect) {
		t.Fatalf("got %v", err)
	}
	var out bytes.Buffer
	if _, err := hub.Download(ctx, sample.Manifest, &out); !errors.Is(err, ErrRedirect) || out.Len() != 0 {
		t.Fatalf("download: got %v", err)
	}
}

func TestDownload(t *testing.T) {
	base := serve(t, func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/dl/editor/1.1.5/riscv64" {
			http.NotFound(w, r)
			return
		}
		_, _ = io.WriteString(w, "hello")
	})
	hub, _ := NewHub(base, options())
	var out bytes.Buffer
	n, err := hub.Download(ctx, sample.Manifest, &out)
	if err != nil || n != 5 || out.String() != "hello" {
		t.Fatalf("got %d, %q, %v", n, out.String(), err)
	}
	missing := sample.Manifest
	missing.Name = "shell"
	if _, err := hub.Download(ctx, missing, &out); !errors.Is(err, ErrStatus) {
		t.Fatalf("missing: got %v", err)
	}
}

func TestDownloadNeverAsksForAPathOutsideTheGrammar(t *testing.T) {
	asked := 0
	hub, _ := NewHub(serve(t, func(http.ResponseWriter, *http.Request) { asked++ }), options())
	for _, name := range []string{"../../etc/passwd", "a/b", "", "a\x00"} {
		wanted := sample.Manifest
		wanted.Name = name
		if _, err := hub.Download(ctx, wanted, io.Discard); !errors.Is(err, manifest.ErrName) {
			t.Errorf("%q: got %v", name, err)
		}
	}
	if asked != 0 {
		t.Fatalf("%d requests were sent for names that are not names", asked)
	}
}

// The hub promises 5 bytes in the index and then sends far more.
func TestDownloadIsBoundedByTheSignedSize(t *testing.T) {
	announced := serve(t, func(w http.ResponseWriter, _ *http.Request) {
		w.Header().Set("Content-Length", "4096")
		_, _ = w.Write(bytes.Repeat([]byte("x"), 4096))
	})
	hub, _ := NewHub(announced, options())
	var out bytes.Buffer
	if _, err := hub.Download(ctx, sample.Manifest, &out); !errors.Is(err, manifest.ErrSizeMismatch) || out.Len() != 0 {
		t.Fatalf("announced: got %v, %d bytes written", err, out.Len())
	}
	endless := serve(t, func(w http.ResponseWriter, _ *http.Request) {
		w.(http.Flusher).Flush()
		for i := 0; i < 64; i++ {
			_, _ = w.Write(bytes.Repeat([]byte("x"), 1024))
		}
	})
	hub, _ = NewHub(endless, options())
	n, err := hub.Download(ctx, sample.Manifest, &out)
	if err != nil || n != 6 || out.Len() != 6 {
		t.Fatalf("unannounced: got %d, %v, %d bytes written", n, err, out.Len())
	}
}

// A hub that starts an answer and never finishes it is given up on.
func TestANeverEndingBodyTimesOut(t *testing.T) {
	base := serve(t, func(w http.ResponseWriter, r *http.Request) {
		_, _ = io.WriteString(w, "he")
		w.(http.Flusher).Flush()
		<-r.Context().Done()
	})
	hub, _ := NewHub(base, Options{Timeout: 300 * time.Millisecond, MaxIndex: 1024})
	started := time.Now()
	if _, err := hub.Download(ctx, sample.Manifest, io.Discard); err == nil {
		t.Fatal("a body that never ends was accepted")
	}
	if _, err := hub.Index(ctx); err == nil {
		t.Fatal("an index that never ends was accepted")
	}
	if took := time.Since(started); took > 5*time.Second {
		t.Fatalf("giving up took %v", took)
	}
}

func TestACancelledContextStopsTheRequest(t *testing.T) {
	hub, _ := NewHub(serve(t, func(w http.ResponseWriter, _ *http.Request) { _, _ = io.WriteString(w, "{}") }), options())
	cancelled, cancel := context.WithCancel(ctx)
	cancel()
	if _, err := hub.Index(cancelled); !errors.Is(err, context.Canceled) {
		t.Fatalf("got %v", err)
	}
}

func TestNewHubRefusesABadURL(t *testing.T) {
	if _, err := NewHub("file:///etc", options()); !errors.Is(err, ErrHubURL) {
		t.Fatalf("got %v", err)
	}
	if _, err := NewUploader("http://user:pw@hub", options()); !errors.Is(err, ErrHubURL) || strings.Contains(err.Error(), "pw") {
		t.Fatalf("got %v", err)
	}
}
