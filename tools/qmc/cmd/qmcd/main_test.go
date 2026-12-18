package main

import (
	"bufio"
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/api"
	"mattmierzwinski.com/rio/tools/qmc/internal/httpd"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// The composition root's own logic: which sources are wired, what the
// board is called, and the one-connection mode.

// sources points the file-backed sources at a directory holding only a
// thermal file — the board's situation, where /proc/meminfo and
// /proc/stat do not exist.
func sources(t *testing.T) string {
	t.Helper()
	dir := t.TempDir()
	path := filepath.Join(dir, "thermal")
	if err := os.WriteFile(path, []byte("temp_millidegrees: 38299\nsensor: starfive,jh7110-temp\n"), 0o600); err != nil {
		t.Fatalf("write: %v", err)
	}
	*thermal, *meminfo, *stat = path, filepath.Join(dir, "meminfo"), filepath.Join(dir, "stat")
	t.Cleanup(func() {
		*thermal, *meminfo, *stat = procsourceDefaults()
	})
	return dir
}

// procsourceDefaults is what the flags hold when nobody has changed them.
func procsourceDefaults() (string, string, string) {
	return "/proc/thermal", "/proc/meminfo", "/proc/stat"
}

// Every source is wired whether or not its file exists, because a metric
// that is missing has to be reported as missing rather than omitted.
func TestEverySourceIsWiredEvenWhenItsFileIsNotThere(t *testing.T) {
	sources(t)
	collector, err := collect()
	if err != nil {
		t.Fatalf("collect: %v", err)
	}
	snap := collector.Collect()
	if snap.Board == "" || snap.UptimeNS <= 0 {
		t.Fatalf("the snapshot's own fields are wrong: %+v", snap)
	}
	have := map[string]bool{}
	for _, r := range snap.Readings {
		have[r.Key] = r.Available
	}
	for _, key := range []string{
		proto.KeyTempCelsius, proto.KeyCPUCount, proto.KeyCPUBusyPercent,
		proto.KeyMemTotalBytes, proto.KeyDaemonHeapBytes,
	} {
		if _, reported := have[key]; !reported {
			t.Fatalf("%s is not reported at all; have %v", key, have)
		}
	}
	if !have[proto.KeyTempCelsius] || !have[proto.KeyCPUCount] {
		t.Fatalf("a metric that is there was reported as missing: %v", have)
	}
	if have[proto.KeyMemTotalBytes] || have[proto.KeyCPUBusyPercent] {
		t.Fatalf("a metric with no source was reported as available: %v", have)
	}
}

func TestBoardNameUsesTheNameGiven(t *testing.T) {
	*name = "bench board"
	t.Cleanup(func() { *name = "" })
	if boardName() != "bench board" {
		t.Fatalf("boardName() = %q", boardName())
	}
}

func TestBoardNameFallsBackToTheKernelsHostname(t *testing.T) {
	*name = ""
	host, err := os.Hostname()
	if err != nil {
		t.Skipf("this machine has no hostname: %v", err)
	}
	if got := boardName(); got != host {
		t.Fatalf("boardName() = %q, want the hostname %q", got, host)
	}
}

func TestClockMeasuresTheDaemonsOwnUptime(t *testing.T) {
	if clock().UptimeNanos() <= 0 {
		t.Fatalf("uptime = %d", clock().UptimeNanos())
	}
}

// -print is how the board itself can be asked what it would report, over
// the serial console, with nothing listening.
func TestPrintWritesTheSameDocumentAClientWouldGet(t *testing.T) {
	sources(t)
	collector, err := collect()
	if err != nil {
		t.Fatalf("collect: %v", err)
	}
	resp := api.New(collector, clock()).Handle(api.Request{Method: api.MethodGet, Path: proto.PathMetrics})
	snap, err := proto.DecodeSnapshot(resp.Body)
	if err != nil {
		t.Fatalf("the printed document is not a snapshot: %v", err)
	}
	if _, ok := snap.Find(proto.KeyTempCelsius); !ok {
		t.Fatalf("the document carries no temperature: %s", resp.Body)
	}
}

// -once serves one connection and ends, so a scripted check does not have
// to kill the daemon and guess why it died.
func TestOnceServesOneConnectionAndEnds(t *testing.T) {
	sources(t)
	collector, err := collect()
	if err != nil {
		t.Fatalf("collect: %v", err)
	}
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	*once = true
	t.Cleanup(func() { *once = false })
	service := httpd.New(listener, api.New(collector, clock()), time.Second)
	done := make(chan error, 1)
	go func() { done <- serve(service, listener) }()
	status := askOnce(t, listener.Addr().String())
	if !strings.HasPrefix(status, "HTTP/1.1 200") {
		t.Fatalf("the one connection was answered %q", status)
	}
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("serve: %v", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("-once did not end after one connection")
	}
}

// askOnce makes one request and returns the status line.
func askOnce(t *testing.T, addr string) string {
	t.Helper()
	conn, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatalf("dial: %v", err)
	}
	defer func() { _ = conn.Close() }()
	if _, err := conn.Write([]byte("GET " + proto.PathHealth + " HTTP/1.1\r\nHost: board\r\n\r\n")); err != nil {
		t.Fatalf("write: %v", err)
	}
	line, err := bufio.NewReader(conn).ReadString('\n')
	if err != nil {
		t.Fatalf("read: %v", err)
	}
	return strings.TrimRight(line, "\r\n")
}

func TestRunReportsAnAddressItCannotListenOn(t *testing.T) {
	sources(t)
	*addr = "256.256.256.256:1"
	t.Cleanup(func() { *addr = ":" + proto.DefaultPort })
	if err := run(); err == nil {
		t.Fatal("an impossible address was accepted")
	}
}

func BenchmarkCollect(b *testing.B) {
	collector, err := collect()
	if err != nil {
		b.Fatalf("collect: %v", err)
	}
	for b.Loop() {
		collector.Collect()
	}
}
