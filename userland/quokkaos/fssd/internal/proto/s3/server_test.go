package s3

import (
	"context"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strings"
	"testing"
	"time"
)

func TestPresignedGet(t *testing.T) {
	h := newHarness(t, nil)
	h.writeFile("photos", "v/clip.mp4", "video")
	u := h.presign("GET", "/photos/v/clip.mp4", nil, "60", signOpts{})
	st, body, hdr := h.get("GET", u, nil)
	if st != 200 || string(body) != "video" || hdr.Get("Content-Type") != "video/mp4" {
		t.Fatalf("presigned get %d %q %s", st, body, hdr.Get("Content-Type"))
	}
	st, body, _ = h.get("GET", u, http.Header{"Range": {"bytes=1-2"}})
	if st != 206 || string(body) != "id" {
		t.Fatalf("presigned range %d %q", st, body)
	}
}

func TestPresignedPut(t *testing.T) {
	h := newHarness(t, nil)
	u := h.presign("PUT", "/photos/up.txt", nil, "60", signOpts{})
	req, _ := http.NewRequest("PUT", u, strings.NewReader("uploaded"))
	st, body, _ := h.send(req)
	mustStatus(t, "presigned put", st, body, 200, "")
	if got, _ := h.file("photos", "up.txt"); got != "uploaded" {
		t.Fatalf("stored %q", got)
	}
}

func TestVirtualHostStyle(t *testing.T) {
	h := newHarness(t, func(c *Config) { c.Domain = "s3.local" })
	h.writeFile("photos", "v.txt", "vhost")
	req, _ := h.newSigned("GET", "/v.txt", nil, nil, nil, signOpts{host: "photos.s3.local"})
	st, body, _ := h.send(req)
	if st != 200 || string(body) != "vhost" {
		t.Fatalf("vhost get %d %q", st, body)
	}
}

func TestServeStopsOnContext(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	srv := New(Config{ShutdownTimeout: time.Second}, Deps{Directory: &fakeDirectory{}, Auth: &fakeAuth{}})
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan error, 1)
	go func() { done <- srv.Serve(ctx, ln) }()
	resp, err := http.Get("http://" + ln.Addr().String() + "/")
	if err != nil || resp.StatusCode != 403 {
		t.Fatalf("anonymous request: %v %v", resp, err)
	}
	_ = resp.Body.Close()
	cancel()
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("Serve: %v", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("Serve did not return")
	}
	if c, err := net.Dial("tcp", ln.Addr().String()); err == nil {
		_ = c.Close()
		t.Fatal("listener still open after Serve returned")
	}
}

func TestServeAgainOnNewListener(t *testing.T) {
	srv := New(Config{ShutdownTimeout: time.Second}, Deps{Directory: &fakeDirectory{}, Auth: &fakeAuth{}})
	for range 2 {
		ln, err := net.Listen("tcp", "127.0.0.1:0")
		if err != nil {
			t.Fatal(err)
		}
		ctx, cancel := context.WithCancel(context.Background())
		done := make(chan error, 1)
		go func() { done <- srv.Serve(ctx, ln) }()
		resp, err := http.Get("http://" + ln.Addr().String() + "/")
		if err != nil || resp.StatusCode != 403 {
			t.Fatalf("request: %v %v", resp, err)
		}
		_ = resp.Body.Close()
		cancel()
		if err := <-done; err != nil {
			t.Fatal(err)
		}
	}
}

func TestSlowDownWhenSlotsFull(t *testing.T) {
	s := New(Config{MaxConcurrent: 1}, Deps{Directory: &fakeDirectory{}, Auth: &fakeAuth{}}).(*server)
	s.slots <- struct{}{}
	rec := httptest.NewRecorder()
	s.ServeHTTP(rec, httptest.NewRequest("GET", "/", nil))
	if rec.Code != 503 || errorCode(rec.Body.Bytes()) != "SlowDown" {
		t.Fatalf("full slots: %d %s", rec.Code, rec.Body.String())
	}
}

func TestConfigDefaults(t *testing.T) {
	c := Config{}.withDefaults()
	if c.Region != "us-east-1" || c.MaxObjectSize != 5<<30 || c.MinPartSize != 5<<20 || c.MaxClockSkew != 15*time.Minute || c.Now == nil {
		t.Fatalf("defaults %+v", c)
	}
	if (Config{Region: "eu-west-1"}).withDefaults().Region != "eu-west-1" {
		t.Fatal("explicit region overridden")
	}
}

func TestInvalidQueryAndBucket(t *testing.T) {
	h := newHarness(t, nil)
	st, body, _ := h.get("GET", h.base+"/photos?a=%zz", nil)
	mustStatus(t, "bad escape", st, body, 400, "InvalidArgument")
	st, body, _ = h.get("GET", h.base+"/photos/"+url.PathEscape("a\\b"), nil)
	mustStatus(t, "bad key", st, body, 400, "InvalidArgument")
}

func TestLogsCarryNoSecrets(t *testing.T) {
	h := newHarness(t, nil)
	h.do("PUT", "/photos/l.txt", nil, []byte("x"), nil, signOpts{})
	h.get("GET", h.presign("GET", "/photos/l.txt", nil, "60", signOpts{}), nil)
	h.do("GET", "/photos/l.txt", nil, nil, nil, signOpts{secret: "wrong", key: aliceKey})
	logs := h.logs.String()
	if !strings.Contains(logs, "s3 request") {
		t.Fatal("nothing logged")
	}
	for _, bad := range []string{aliceSecret, "Signature=", "Credential=", "X-Amz-"} {
		if strings.Contains(logs, bad) {
			t.Fatalf("log carries %q:\n%s", bad, logs)
		}
	}
}
