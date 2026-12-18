package main

import (
	"context"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync/atomic"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

type countingStats struct{ n atomic.Int32 }

func (c *countingStats) Take() stats.Snapshot {
	c.n.Add(1)
	return stats.Snapshot{Kernel: "minikern"}
}

func get(t *testing.T, h http.Handler, path string) *httptest.ResponseRecorder {
	t.Helper()
	w := httptest.NewRecorder()
	h.ServeHTTP(w, httptest.NewRequest(http.MethodGet, path, nil))
	return w
}

func TestRequestsDoNotDriveTheCollector(t *testing.T) {
	src := &countingStats{}
	r, err := newRouter(newSampler(src))
	if err != nil {
		t.Fatal(err)
	}
	for range 20 {
		if w := get(t, r, "/api/stats"); w.Code != http.StatusOK {
			t.Fatalf("status %d", w.Code)
		}
	}
	if n := src.n.Load(); n != 1 {
		t.Fatalf("collector ran %d times for 20 requests", n)
	}
}

func TestSamplerRefreshesAndStops(t *testing.T) {
	src := &countingStats{}
	s := newSampler(src)
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	go func() { s.run(ctx, 5*time.Millisecond); close(done) }()
	time.Sleep(40 * time.Millisecond)
	cancel()
	<-done
	if src.n.Load() < 2 {
		t.Fatal("sampler never resampled")
	}
}

func TestNoDirectoryListingAndHeaders(t *testing.T) {
	r, err := newRouter(newSampler(&countingStats{}))
	if err != nil {
		t.Fatal(err)
	}
	for _, p := range []string{"/static/", "/static/fonts/", "/static/../index.html", "/static/nope.js"} {
		if w := get(t, r, p); w.Code != http.StatusNotFound {
			t.Errorf("%s: %d, want 404", p, w.Code)
		}
	}
	w := get(t, r, "/static/app.js")
	if w.Code != http.StatusOK {
		t.Fatalf("app.js: %d", w.Code)
	}
	for _, h := range []string{"Content-Security-Policy", "X-Content-Type-Options", "X-Frame-Options"} {
		if w.Header().Get(h) == "" {
			t.Errorf("missing %s", h)
		}
	}
}

func TestServerHasTimeouts(t *testing.T) {
	s := newServer(":0", http.NotFoundHandler())
	if s.ReadHeaderTimeout == 0 || s.ReadTimeout == 0 || s.WriteTimeout == 0 || s.IdleTimeout == 0 {
		t.Fatal("a timeout is unset")
	}
}

// fixedStats answers one snapshot a test chose.
type fixedStats struct{ snap stats.Snapshot }

func (f fixedStats) Take() stats.Snapshot { return f.snap }

func TestTemperatureIsANumberOrNullInTheJSON(t *testing.T) {
	warm := 41.7
	cases := map[string]stats.Snapshot{
		`"temp_c":41.7`: {TempC: &warm, Processes: []stats.Process{{PID: "1", Name: "init"}}},
		`"temp_c":null`: {},
	}
	for want, snap := range cases {
		r, err := newRouter(newSampler(fixedStats{snap: snap}))
		if err != nil {
			t.Fatal(err)
		}
		body := get(t, r, "/api/stats").Body.String()
		if !strings.Contains(body, want) || strings.Contains(body, "temp_millidegrees") {
			t.Fatalf("body %s, want %s", body, want)
		}
		if snap.Processes != nil && !strings.Contains(body, `"name":"init"`) {
			t.Fatalf("the process name is missing: %s", body)
		}
	}
}
