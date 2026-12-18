package api

import (
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

// A body stored slower than the server's write timeout still gets its
// answer: every read moves the write deadline on (a slow SD card took
// longer to store an 8 MiB chunk than the write deadline set at the start).
func TestSlowStoreStillAnswers(t *testing.T) {
	old := transferStall
	transferStall = 300 * time.Millisecond
	defer func() { transferStall = old }()
	srv := httptest.NewUnstartedServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		body := newProgressReader(w, r)
		buf := make([]byte, 4)
		for {
			if _, err := body.Read(buf); err != nil {
				break
			}
			time.Sleep(150 * time.Millisecond) // the disk, slower than the network
		}
		extendAnswer(w)
		_, _ = io.WriteString(w, "stored")
	}))
	srv.Config.WriteTimeout = 200 * time.Millisecond
	srv.Start()
	defer srv.Close()
	resp, err := http.Post(srv.URL, "application/octet-stream", strings.NewReader("0123456789abcdef"))
	if err != nil {
		t.Fatalf("no answer after a slow store: %v", err)
	}
	defer func() { _ = resp.Body.Close() }()
	got, _ := io.ReadAll(resp.Body)
	if string(got) != "stored" {
		t.Fatalf("answer %q", got)
	}
}
