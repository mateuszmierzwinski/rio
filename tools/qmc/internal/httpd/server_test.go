package httpd

import (
	"bufio"
	"net"
	"strings"
	"testing"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/api"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// fakeHandler answers whatever a test told it to, and records what it was
// asked — which is how a test proves the transport parsed a request
// rather than guessing at it.
type fakeHandler struct {
	resp api.Response
	seen []api.Request
}

func (f *fakeHandler) Handle(req api.Request) api.Response {
	f.seen = append(f.seen, req)
	return f.resp
}

// okHandler answers a small JSON document.
func okHandler() *fakeHandler {
	return &fakeHandler{resp: api.Response{
		Status: api.StatusOK, ContentType: proto.ContentType, Body: []byte(`{"api":1,"ok":true}`),
	}}
}

// speak sends a raw request down a pipe to one served connection and
// returns everything written back. It is the whole transport under test,
// with no socket and no listener.
func speak(t *testing.T, h api.Handler, raw string) string {
	t.Helper()
	ours, theirs := net.Pipe()
	service := New(nil, h, time.Second)
	done := make(chan struct{})
	go func() {
		defer close(done)
		service.ServeOne(theirs)
	}()
	// The write is its own goroutine because a refusal closes the
	// connection *before* the rest of an over-long request has been read —
	// which is the point of the bounds — and net.Pipe is unbuffered, so a
	// synchronous write would block and then fail on a closed pipe. A
	// short write here is the expected behaviour, not a test failure.
	go func() { _, _ = ours.Write([]byte(raw)) }()
	reply := new(strings.Builder)
	buf := make([]byte, 4096)
	for {
		n, err := ours.Read(buf)
		reply.Write(buf[:n])
		if err != nil {
			break
		}
	}
	<-done
	_ = ours.Close()
	return reply.String()
}

func TestAGetReachesTheHandlerAndIsAnswered(t *testing.T) {
	h := okHandler()
	reply := speak(t, h, "GET /v1/metrics HTTP/1.1\r\nHost: board\r\nUser-Agent: curl/8\r\n\r\n")
	if !strings.HasPrefix(reply, "HTTP/1.1 200 OK\r\n") {
		t.Fatalf("the status line is wrong: %q", firstLine(reply))
	}
	if len(h.seen) != 1 || h.seen[0].Method != "GET" || h.seen[0].Path != "/v1/metrics" {
		t.Fatalf("the handler saw %+v", h.seen)
	}
	if !strings.HasSuffix(reply, `{"api":1,"ok":true}`) {
		t.Fatalf("the body is wrong: %q", reply)
	}
}

func TestTheReplyCarriesALengthAndCloses(t *testing.T) {
	reply := speak(t, okHandler(), "GET /v1/health HTTP/1.1\r\n\r\n")
	for _, want := range []string{
		"Content-Length: 19", "Connection: close",
		"Content-Type: application/json", "X-Content-Type-Options: nosniff",
	} {
		if !strings.Contains(reply, want) {
			t.Fatalf("the reply has no %q: %q", want, reply)
		}
	}
}

// Rule 28.3, and the Date header: a board with no real-time clock must not
// claim to know the time, and no version goes to an anonymous caller.
func TestTheReplyNamesNeitherADateNorAVersion(t *testing.T) {
	reply := speak(t, okHandler(), "GET /v1/health HTTP/1.1\r\n\r\n")
	head, _, _ := strings.Cut(reply, "\r\n\r\n")
	for _, forbidden := range []string{"Date:", "Server:"} {
		if strings.Contains(head, forbidden) {
			t.Fatalf("the headers carry %q: %q", forbidden, head)
		}
	}
}

func TestAQueryIsDroppedBeforeTheHandlerSeesThePath(t *testing.T) {
	h := okHandler()
	speak(t, h, "GET /v1/metrics?all=1&x=../../etc/passwd HTTP/1.1\r\n\r\n")
	if len(h.seen) != 1 || h.seen[0].Path != "/v1/metrics" {
		t.Fatalf("the path reached the handler as %+v", h.seen)
	}
}

func TestATraversalIsNotNormalisedIntoAKnownPath(t *testing.T) {
	h := okHandler()
	speak(t, h, "GET /v1/../v1/metrics HTTP/1.1\r\n\r\n")
	if len(h.seen) != 1 || h.seen[0].Path != "/v1/../v1/metrics" {
		t.Fatalf("the transport normalised a path: %+v", h.seen)
	}
}

func TestAnHTTP10RequestIsAnswered(t *testing.T) {
	reply := speak(t, okHandler(), "GET /v1/health HTTP/1.0\r\n\r\n")
	if !strings.HasPrefix(reply, "HTTP/1.1 200") {
		t.Fatalf("an HTTP/1.0 request was refused: %q", firstLine(reply))
	}
}

func TestRequestsThatAreRefusedBeforeTheHandler(t *testing.T) {
	cases := []struct {
		name, raw string
		want      string
	}{
		{"no version", "GET /v1/metrics\r\n\r\n", "400"},
		{"an unknown version", "GET /v1/metrics HTTP/9.9\r\n\r\n", "400"},
		{"not a request at all", "hello there\r\n\r\n", "400"},
		{"a target that is not a path", "GET v1/metrics HTTP/1.1\r\n\r\n", "400"},
		{"an absolute URL", "GET http://board/v1/metrics HTTP/1.1\r\n\r\n", "400"},
		{"a control byte in the target", "GET /v1/\x1b[2Jmetrics HTTP/1.1\r\n\r\n", "400"},
		{"a request line past the bound", "GET /" + strings.Repeat("a", MaxLine) + " HTTP/1.1\r\n\r\n", "413"},
		{"a header past the bound", "GET /v1/health HTTP/1.1\r\nX: " + strings.Repeat("a", MaxLine) + "\r\n\r\n", "413"},
		{"more headers than it reads", "GET /v1/health HTTP/1.1\r\n" + strings.Repeat("X: y\r\n", MaxHeaders+1) + "\r\n", "413"},
		{"a path past the bound", "GET /" + strings.Repeat("a", MaxPath) + " HTTP/1.1\r\n\r\n", "400"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			h := okHandler()
			reply := speak(t, h, c.raw)
			if !strings.HasPrefix(reply, "HTTP/1.1 "+c.want) {
				t.Fatalf("answered %q, want %s", firstLine(reply), c.want)
			}
			if len(h.seen) != 0 {
				t.Fatalf("a refused request still reached the handler: %+v", h.seen)
			}
		})
	}
}

// A refusal must say what this server objected to and nothing the caller
// sent: the message is where a log forgery or a reflected payload would
// get in.
func TestARefusalDoesNotEchoTheRequest(t *testing.T) {
	reply := speak(t, okHandler(), "GET /"+strings.Repeat("Z", 600)+" HTTP/1.1\r\n\r\n")
	body, _, _ := strings.Cut(reply, "ZZZ")
	if strings.Contains(reply, strings.Repeat("Z", 20)) {
		t.Fatalf("the refusal echoed the target: %q", body)
	}
	if _, err := proto.DecodeFault([]byte(afterHead(reply))); err != nil {
		t.Fatalf("the refusal is not a fault document: %q", afterHead(reply))
	}
}

// A body is never read, so a client that announces one and sends it gets
// its request answered and nothing else happens.
func TestABodyIsIgnored(t *testing.T) {
	h := okHandler()
	reply := speak(t, h, "GET /v1/metrics HTTP/1.1\r\nContent-Length: 11\r\n\r\nhello there")
	if !strings.HasPrefix(reply, "HTTP/1.1 200") {
		t.Fatalf("answered %q", firstLine(reply))
	}
	if len(h.seen) != 1 {
		t.Fatalf("the handler saw %d requests, want one", len(h.seen))
	}
}

// A client that connects and says nothing must cost one timeout, not the
// daemon's availability: the server answers one connection at a time.
func TestAConnectionThatSaysNothingEndsOnItsDeadline(t *testing.T) {
	ours, theirs := net.Pipe()
	service := New(nil, okHandler(), 50*time.Millisecond)
	done := make(chan struct{})
	go func() {
		defer close(done)
		service.ServeOne(theirs)
	}()
	select {
	case <-done:
	case <-time.After(5 * time.Second):
		t.Fatal("a silent connection held the server")
	}
	_ = ours.Close()
}

func TestServeAnswersEveryConnectionAndCloseStopsIt(t *testing.T) {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	service := New(listener, okHandler(), time.Second)
	served := make(chan error, 1)
	go func() { served <- service.Serve() }()
	for range 2 {
		if status := ask(t, listener.Addr().String()); !strings.HasPrefix(status, "HTTP/1.1 200") {
			t.Fatalf("answered %q", status)
		}
	}
	if err := service.Close(); err != nil {
		t.Fatalf("close: %v", err)
	}
	if err := <-served; err != nil {
		t.Fatalf("Serve reported a deliberate close as a failure: %v", err)
	}
}

// ask makes one real request over TCP and returns the status line.
func ask(t *testing.T, addr string) string {
	t.Helper()
	conn, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatalf("dial: %v", err)
	}
	defer func() { _ = conn.Close() }()
	if _, err := conn.Write([]byte("GET /v1/health HTTP/1.1\r\nHost: x\r\n\r\n")); err != nil {
		t.Fatalf("write: %v", err)
	}
	line, err := bufio.NewReader(conn).ReadString('\n')
	if err != nil {
		t.Fatalf("read: %v", err)
	}
	return strings.TrimRight(line, "\r\n")
}

// firstLine is a reply's status line, for a readable failure message.
func firstLine(reply string) string {
	line, _, _ := strings.Cut(reply, "\r\n")
	return line
}

// afterHead is a reply's body.
func afterHead(reply string) string {
	_, body, _ := strings.Cut(reply, "\r\n\r\n")
	return body
}

func BenchmarkServeOne(b *testing.B) {
	h := okHandler()
	raw := []byte("GET /v1/metrics HTTP/1.1\r\nHost: board\r\n\r\n")
	for b.Loop() {
		ours, theirs := net.Pipe()
		service := New(nil, h, time.Second)
		go func() {
			_, _ = ours.Write(raw)
			_, _ = ours.Read(make([]byte, 1024))
			_ = ours.Close()
		}()
		service.ServeOne(theirs)
	}
}
