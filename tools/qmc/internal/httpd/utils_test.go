package httpd

import (
	"bufio"
	"errors"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/tools/qmc/internal/api"
)

// reader is a bounded reader over a text, exactly as the server builds one
// — the bound is structural, so a test that used a bigger buffer would be
// testing a different server.
func reader(text string) *bufio.Reader {
	return bufio.NewReaderSize(strings.NewReader(text), MaxLine)
}

func TestReadLine(t *testing.T) {
	r := reader("first\r\nsecond\n")
	for _, want := range []string{"first", "second"} {
		got, err := readLine(r)
		if err != nil || got != want {
			t.Fatalf("readLine = %q, %v; want %q", got, err, want)
		}
	}
	if _, err := readLine(r); err == nil {
		t.Fatal("reading past the end reported no error")
	}
}

func TestReadLineRefusesALineLongerThanItReads(t *testing.T) {
	_, err := readLine(reader(strings.Repeat("a", MaxLine+10) + "\r\n"))
	if !errors.Is(err, ErrLineTooLong) {
		t.Fatalf("err = %v, want ErrLineTooLong", err)
	}
}

func TestParseRequestLine(t *testing.T) {
	req, err := parseRequestLine("GET /v1/metrics HTTP/1.1")
	if err != nil || req.method != "GET" || req.target != "/v1/metrics" || req.version != "HTTP/1.1" {
		t.Fatalf("req = %+v, err = %v", req, err)
	}
}

func TestParseRequestLineRefusals(t *testing.T) {
	cases := []struct {
		name, line string
		want       error
	}{
		{"two fields", "GET /v1/metrics", ErrMalformed},
		{"four fields", "GET /v1/metrics HTTP/1.1 extra", ErrMalformed},
		{"empty", "", ErrMalformed},
		{"a version from the future", "GET / HTTP/2", ErrVersion},
		{"not a version", "GET / HTTP/1.1.1", ErrVersion},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			if _, err := parseRequestLine(c.line); !errors.Is(err, c.want) {
				t.Fatalf("err = %v, want %v", err, c.want)
			}
		})
	}
}

func TestSkipHeadersStopsAtTheBlankLine(t *testing.T) {
	r := reader("Host: board\r\nAccept: */*\r\n\r\nbody bytes\n")
	if err := skipHeaders(r); err != nil {
		t.Fatalf("skipHeaders: %v", err)
	}
	rest, _ := readLine(r)
	if rest != "body bytes" {
		t.Fatalf("the reader is positioned at %q, want the body", rest)
	}
}

func TestSkipHeadersRefusesAFlood(t *testing.T) {
	flood := strings.Repeat("X: y\r\n", MaxHeaders+1) + "\r\n"
	if err := skipHeaders(reader(flood)); !errors.Is(err, ErrTooManyHeaders) {
		t.Fatalf("err = %v, want ErrTooManyHeaders", err)
	}
}

func TestSkipHeadersOnATruncatedRequest(t *testing.T) {
	if err := skipHeaders(reader("Host: board\r\n")); err == nil {
		t.Fatal("headers with no end were accepted")
	}
}

func TestReadRequest(t *testing.T) {
	req, err := readRequest(reader("GET /v1/health HTTP/1.1\r\nHost: b\r\n\r\n"))
	if err != nil || req.target != "/v1/health" {
		t.Fatalf("req = %+v, err = %v", req, err)
	}
}

func TestPathOf(t *testing.T) {
	cases := []struct {
		name, target, want string
	}{
		{"plain", "/v1/metrics", "/v1/metrics"},
		{"a query", "/v1/metrics?x=1", "/v1/metrics"},
		{"a fragment", "/v1/metrics#top", "/v1/metrics"},
		{"root", "/", "/"},
		{"not normalised", "/v1/../v1/metrics", "/v1/../v1/metrics"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			got, err := pathOf(c.target)
			if err != nil || got != c.want {
				t.Fatalf("pathOf(%q) = %q, %v; want %q", c.target, got, err, c.want)
			}
		})
	}
}

func TestPathOfRefusals(t *testing.T) {
	cases := []struct{ name, target string }{
		{"relative", "v1/metrics"},
		{"empty", ""},
		{"an absolute URL", "http://board/v1/metrics"},
		{"an escape sequence", "/v1/\x1b[2J"},
		{"a newline", "/v1/metrics\nGET /v1/health"},
		{"a NUL", "/v1/\x00"},
		{"not ASCII", "/v1/é"},
		{"longer than the bound", "/" + strings.Repeat("a", MaxPath)},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			if _, err := pathOf(c.target); !errors.Is(err, ErrTarget) {
				t.Fatalf("pathOf(%q) err = %v, want ErrTarget", c.target, err)
			}
		})
	}
}

func TestPrintable(t *testing.T) {
	if !printable("/v1/metrics?x=1") {
		t.Fatal("an ordinary path was called unprintable")
	}
	for _, text := range []string{"\x1b", "a\x00b", "line\n", "é", "\x7f"} {
		if printable(text) {
			t.Fatalf("%q was called printable", text)
		}
	}
}

func TestStatusFor(t *testing.T) {
	cases := map[error]int{
		ErrLineTooLong:               api.StatusTooLarge,
		ErrTooManyHeaders:            api.StatusTooLarge,
		ErrMalformed:                 api.StatusBadRequest,
		ErrVersion:                   api.StatusBadRequest,
		ErrTarget:                    api.StatusBadRequest,
		errors.New("something else"): api.StatusBadRequest,
	}
	for err, want := range cases {
		if got := statusFor(err); got != want {
			t.Fatalf("statusFor(%v) = %d, want %d", err, got, want)
		}
	}
}

func TestFaultBodyIsQuotedJSON(t *testing.T) {
	body := string(faultBody(errors.New(`a "quoted" reason` + "\n")))
	if !strings.Contains(body, `"api":1`) || strings.Contains(body, "\n") {
		t.Fatalf("the fault body is not one line of JSON: %q", body)
	}
}

func TestWriteResponse(t *testing.T) {
	out := new(strings.Builder)
	err := writeResponse(out, api.Response{Status: api.StatusOK, ContentType: "application/json", Body: []byte("{}")})
	if err != nil {
		t.Fatalf("writeResponse: %v", err)
	}
	if !strings.HasPrefix(out.String(), "HTTP/1.1 200 OK\r\n") || !strings.HasSuffix(out.String(), "\r\n\r\n{}") {
		t.Fatalf("the reply is malformed: %q", out.String())
	}
}

func TestWriteResponseReportsAWriteThatFailed(t *testing.T) {
	if err := writeResponse(brokenWriter{}, api.Response{Status: api.StatusOK}); err == nil {
		t.Fatal("a failed write was reported as success")
	}
}

// brokenWriter fails every write: a board whose client has gone away.
type brokenWriter struct{}

func (brokenWriter) Write([]byte) (int, error) { return 0, errors.New("gone") }

func TestStatusLineFallsBackForAnUnknownStatus(t *testing.T) {
	if got := statusLine(999); got != statusLines[api.StatusServerError] {
		t.Fatalf("statusLine(999) = %q", got)
	}
	if got := statusLine(api.StatusNotFound); got != "404 Not Found" {
		t.Fatalf("statusLine(404) = %q", got)
	}
}

func BenchmarkReadRequest(b *testing.B) {
	raw := "GET /v1/metrics HTTP/1.1\r\nHost: board\r\nAccept: */*\r\n\r\n"
	for b.Loop() {
		_, _ = readRequest(reader(raw))
	}
}

func BenchmarkReadLine(b *testing.B) {
	for b.Loop() {
		_, _ = readLine(reader("GET /v1/metrics HTTP/1.1\r\n"))
	}
}

func BenchmarkParseRequestLine(b *testing.B) {
	for b.Loop() {
		_, _ = parseRequestLine("GET /v1/metrics HTTP/1.1")
	}
}

func BenchmarkSkipHeaders(b *testing.B) {
	for b.Loop() {
		_ = skipHeaders(reader("Host: board\r\nAccept: */*\r\n\r\n"))
	}
}

func BenchmarkPathOf(b *testing.B) {
	for b.Loop() {
		_, _ = pathOf("/v1/metrics?all=1")
	}
}

func BenchmarkPrintable(b *testing.B) {
	for b.Loop() {
		_ = printable("/v1/metrics?all=1")
	}
}

func BenchmarkStatusFor(b *testing.B) {
	for b.Loop() {
		_ = statusFor(ErrTarget)
	}
}

func BenchmarkFaultBody(b *testing.B) {
	err := errors.New("the request target is not a plain absolute path")
	for b.Loop() {
		_ = faultBody(err)
	}
}

func BenchmarkWriteResponse(b *testing.B) {
	resp := api.Response{Status: api.StatusOK, ContentType: "application/json", Body: []byte(`{"api":1}`)}
	out := new(strings.Builder)
	for b.Loop() {
		out.Reset()
		_ = writeResponse(out, resp)
	}
}

func BenchmarkStatusLine(b *testing.B) {
	for b.Loop() {
		_ = statusLine(api.StatusOK)
	}
}
