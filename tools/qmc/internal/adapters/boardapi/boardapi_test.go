package boardapi

import (
	"context"
	"errors"
	"fmt"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// board is a stand-in daemon: it answers whatever a test told it to, and
// records what it was asked.
type board struct {
	status int
	body   string
	paths  []string
	server *httptest.Server
}

// serve starts a stand-in daemon and returns it with its address.
func serve(t *testing.T, status int, body string) (*board, string) {
	t.Helper()
	b := &board{status: status, body: body}
	b.server = httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		b.paths = append(b.paths, r.URL.Path)
		w.Header().Set("Content-Type", proto.ContentType)
		w.WriteHeader(b.status)
		_, _ = fmt.Fprint(w, b.body)
	}))
	t.Cleanup(b.server.Close)
	return b, strings.TrimPrefix(b.server.URL, "http://")
}

// snapshotJSON is a document the daemon would send.
func snapshotJSON() string {
	data, err := proto.EncodeSnapshot(proto.Snapshot{
		Board:    "visionfive2",
		UptimeNS: 5_000_000_000,
		Metrics: []proto.Metric{{
			Key: proto.KeyTempCelsius, Label: "Die temperature", Unit: proto.UnitCelsius,
			Scope: proto.ScopeSystem, Source: "/proc/thermal", Available: true, Value: 38.3,
		}},
	})
	if err != nil {
		panic(err)
	}
	return string(data)
}

func TestSnapshotReadsADaemonsAnswer(t *testing.T) {
	b, addr := serve(t, 200, snapshotJSON())
	snap, err := New(addr, time.Second).Snapshot(context.Background())
	if err != nil {
		t.Fatalf("Snapshot: %v", err)
	}
	if snap.Board != "visionfive2" || len(snap.Metrics) != 1 {
		t.Fatalf("snapshot = %+v", snap)
	}
	if len(b.paths) != 1 || b.paths[0] != proto.PathMetrics {
		t.Fatalf("the client asked for %v", b.paths)
	}
}

func TestARefusalCarriesTheDaemonsOwnWords(t *testing.T) {
	fault, err := proto.EncodeFault("no such endpoint in API v1")
	if err != nil {
		t.Fatalf("encode: %v", err)
	}
	_, addr := serve(t, 404, string(fault))
	_, err = New(addr, time.Second).Snapshot(context.Background())
	var status *ErrStatus
	if !errors.As(err, &status) {
		t.Fatalf("err = %v, want an ErrStatus", err)
	}
	if status.Status != 404 || !strings.Contains(status.Error(), "no such endpoint") {
		t.Fatalf("the refusal lost its detail: %+v", status)
	}
}

func TestARefusalWithNoDocumentStillNamesItsStatus(t *testing.T) {
	_, addr := serve(t, 500, "not json")
	_, err := New(addr, time.Second).Snapshot(context.Background())
	var status *ErrStatus
	if !errors.As(err, &status) || status.Status != 500 {
		t.Fatalf("err = %v", err)
	}
	if !strings.Contains(status.Error(), "500") {
		t.Fatalf("the status is not in the message: %v", status)
	}
}

func TestADaemonOfAnotherVersionIsRefused(t *testing.T) {
	_, addr := serve(t, 200, `{"api":99,"board":"x","metrics":[]}`)
	_, err := New(addr, time.Second).Snapshot(context.Background())
	var mismatch *proto.ErrVersion
	if !errors.As(err, &mismatch) {
		t.Fatalf("err = %v, want an ErrVersion", err)
	}
}

func TestRubbishIsRefused(t *testing.T) {
	_, addr := serve(t, 200, "<html>a captive portal, not a board</html>")
	if _, err := New(addr, time.Second).Snapshot(context.Background()); err == nil {
		t.Fatal("a page that is not a snapshot was accepted")
	}
}

// A board is a development machine that can answer with anything, so the
// client must bound what it reads rather than trusting a length.
func TestAnOversizedAnswerIsRefusedRatherThanRead(t *testing.T) {
	_, addr := serve(t, 200, strings.Repeat("x", proto.MaxBody+10))
	_, err := New(addr, time.Second).Snapshot(context.Background())
	if !errors.Is(err, proto.ErrTooLarge) {
		t.Fatalf("err = %v, want ErrTooLarge", err)
	}
}

// A board that has gone away — the ordinary case this console is built
// for — is an error the console can show, not a hang.
func TestABoardThatIsNotThereFailsPromptly(t *testing.T) {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	addr := listener.Addr().String()
	if err := listener.Close(); err != nil {
		t.Fatalf("close: %v", err)
	}
	start := time.Now()
	if _, err := New(addr, time.Second).Snapshot(context.Background()); err == nil {
		t.Fatal("a closed port answered")
	}
	if time.Since(start) > 5*time.Second {
		t.Fatalf("it took %v to notice a closed port", time.Since(start))
	}
}

// A board that accepts a connection and then says nothing must cost one
// timeout: without this, a half-dead board would hang the console.
func TestASilentBoardEndsOnTheTimeout(t *testing.T) {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	defer func() { _ = listener.Close() }()
	go func() {
		conn, err := listener.Accept()
		if err == nil {
			time.Sleep(2 * time.Second)
			_ = conn.Close()
		}
	}()
	start := time.Now()
	if _, err := New(listener.Addr().String(), 200*time.Millisecond).Snapshot(context.Background()); err == nil {
		t.Fatal("a silent board answered")
	}
	if time.Since(start) > time.Second {
		t.Fatalf("the timeout took %v", time.Since(start))
	}
}

func TestACancelledContextStopsTheAttempt(t *testing.T) {
	_, addr := serve(t, 200, snapshotJSON())
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if _, err := New(addr, time.Second).Snapshot(ctx); !errors.Is(err, context.Canceled) {
		t.Fatalf("err = %v, want context.Canceled", err)
	}
}

func TestBaseURL(t *testing.T) {
	cases := map[string]string{
		"192.168.86.247:9910":        "http://192.168.86.247:9910",
		"192.168.86.247":             "http://192.168.86.247:" + proto.DefaultPort,
		"http://192.168.86.247:9910": "http://192.168.86.247:9910",
		"board.local":                "http://board.local:" + proto.DefaultPort,
		" 192.168.86.247:9910/":      "http://192.168.86.247:9910",
		"[::1]:9910":                 "http://[::1]:9910",
		// A board address given with https is still spoken to over HTTP:
		// the daemon has no TLS (ROADMAP §1), and silently "upgrading" the
		// URL would make a failure look like a network fault.
		"https://board:9910": "http://board:9910",
	}
	for addr, want := range cases {
		if got := baseURL(addr); got != want {
			t.Fatalf("baseURL(%q) = %q, want %q", addr, got, want)
		}
	}
}

func BenchmarkBaseURL(b *testing.B) {
	for b.Loop() {
		_ = baseURL("192.168.86.247:9910")
	}
}

func BenchmarkSnapshot(b *testing.B) {
	body := snapshotJSON()
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		_, _ = fmt.Fprint(w, body)
	}))
	defer server.Close()
	client := New(strings.TrimPrefix(server.URL, "http://"), time.Second)
	ctx := context.Background()
	for b.Loop() {
		_, _ = client.Snapshot(ctx)
	}
}
