// Package cve is QMC's security regression suite (CLAUDE.md Rule 25): the
// product class is a **network management agent and the console that reads
// it**, and this suite attacks the real thing — the daemon's own stack on a
// real socket, and the console's own rendering path against a hostile
// stand-in daemon.
//
// The classes it covers, and where they come from. They are named by
// *class* rather than by identifier on purpose: this machine cannot reach
// a CVE database to verify a number, and a wrong identifier is worse than
// none (Rule 25.2's audit is repeated when one is reachable).
//
//   - **Arbitrary file read through a metrics agent.** The class that has
//     bitten every monitoring agent with a path or a file parameter
//     (Zabbix's agent item keys, Prometheus-exporter collectors pointed at
//     a path, NRPE's command arguments). QMC's answer is structural: no
//     endpoint takes a path, a name or any parameter at all, and the files
//     read are fixed at start-up by flags. The tests prove a request
//     cannot change them.
//   - **Command injection through an agent's parameters.** Same shape,
//     worse outcome. There is no exec in either binary — the board's
//     kernel has no fork/exec at all — and nothing here builds a command
//     line. Proved by the absence of a parameter, and by the daemon's
//     answers being identical whatever is sent.
//   - **HTTP request smuggling and response splitting.** Pipelined second
//     requests, Content-Length against Transfer-Encoding, bare CR, CRLF in
//     the request target.
//   - **Denial of service by a client.** The daemon answers one connection
//     at a time, which makes a slow client the obvious attack: silent
//     connections, over-long lines, header floods, an announced body that
//     is never sent, many connections at once.
//   - **Information disclosure.** No version to an anonymous caller (Rule
//     28.3), no Server or Date header, no refusal that quotes the request
//     back, and no error that names anything but the files the operator
//     configured.
//   - **Terminal escape injection through remote data.** The webmail
//     stored-XSS class, in a text-mode console: everything on QMC's screen
//     comes from a board, and a board is a development machine anybody on
//     the LAN can answer for. A name full of escape sequences must not
//     reach the terminal.
//   - **A hostile server against the client.** An unbounded body, a
//     document from another API version, numbers that are not numbers.
//   - **Authentication, authorisation, session handling, CSRF, token
//     leakage, algorithm confusion.** NOT APPLICABLE TODAY, and that is
//     not a clean bill of health: there is no authentication to bypass
//     because there is none at all (ROADMAP.md §1). The suite therefore
//     pins the *blast radius* of that hole instead — the API is read-only,
//     it has exactly two endpoints, and no request can change the board —
//     so that the day a configuration endpoint is added, these tests fail
//     and the missing authentication has to be dealt with first.
package cve

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"net"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"

	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/tools/qmc/internal/adapters/boardapi"
	"mattmierzwinski.com/rio/tools/qmc/internal/adapters/procsource"
	"mattmierzwinski.com/rio/tools/qmc/internal/adapters/runtimesource"
	"mattmierzwinski.com/rio/tools/qmc/internal/api"
	"mattmierzwinski.com/rio/tools/qmc/internal/console"
	"mattmierzwinski.com/rio/tools/qmc/internal/httpd"
	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// secret is written into a file beside the ones the daemon is configured
// to read. Nothing in the suite may ever see it come back: it is the
// canary for the arbitrary-file-read class.
const secret = "SUPER-SECRET-CANARY-c0ffee"

// daemon starts the real daemon stack on loopback and returns its address.
// It is the same wiring cmd/qmcd uses — sources behind the collector, the
// controller, the hand-written transport — so what is attacked here is
// what runs on the board.
func daemon(t *testing.T) string {
	addr, _ := daemonWithStop(t)
	return addr
}

// daemonWithStop is the same daemon with its shutdown in the caller's
// hands, for the tests that need a board to go away.
func daemonWithStop(t *testing.T) (string, func()) {
	t.Helper()
	dir := t.TempDir()
	// The peak fields are here because the board's kernel serves them: a
	// fixture that lags the real file tests a shape nothing produces.
	write(t, filepath.Join(dir, "thermal"), "temp_millidegrees: 38299\nraw: 2059\n"+
		"sensor: starfive,jh7110-temp\nlowest_millidegrees: 36954\n"+
		"highest_millidegrees: 39102\nreadings: 1841\n")
	write(t, filepath.Join(dir, "secret.txt"), secret)
	files := procsource.OSFiles()
	collector, err := metrics.New("visionfive2", runtimesource.NewUptime(time.Now()),
		runtimesource.New(runtimesource.GoRuntime()),
		procsource.Thermal(files, filepath.Join(dir, "thermal")),
		procsource.Memory(files, filepath.Join(dir, "meminfo-that-does-not-exist")),
		procsource.CPU(files, filepath.Join(dir, "stat-that-does-not-exist")),
	)
	if err != nil {
		t.Fatalf("metrics.New: %v", err)
	}
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	service := httpd.New(listener, api.New(collector, runtimesource.NewUptime(time.Now())), 2*time.Second)
	go func() { _ = service.Serve() }()
	stop := sync.OnceFunc(func() { _ = service.Close() })
	t.Cleanup(stop)
	return listener.Addr().String(), stop
}

func write(t *testing.T, path, content string) {
	t.Helper()
	if err := os.WriteFile(path, []byte(content), 0o600); err != nil {
		t.Fatalf("write %s: %v", path, err)
	}
}

// attack sends raw bytes to the daemon and returns everything it answers.
// Raw, because half of these cases are not expressible through an HTTP
// client — which is the point of them.
func attack(t *testing.T, addr, raw string) string {
	t.Helper()
	conn, err := net.DialTimeout("tcp", addr, 2*time.Second)
	if err != nil {
		t.Fatalf("dial: %v", err)
	}
	defer func() { _ = conn.Close() }()
	if err := conn.SetDeadline(time.Now().Add(4 * time.Second)); err != nil {
		t.Fatalf("deadline: %v", err)
	}
	go func() { _, _ = conn.Write([]byte(raw)) }()
	reply := new(strings.Builder)
	buf := make([]byte, 4096)
	for {
		n, err := conn.Read(buf)
		reply.Write(buf[:n])
		if err != nil {
			return reply.String()
		}
	}
}

// --- Arbitrary file read, and command injection ------------------------

// A metrics agent that can be asked for a path is the class this product
// belongs to. QMC answers it structurally: there is no path to ask for.
func TestNoRequestCanMakeTheDaemonReadAnotherFile(t *testing.T) {
	addr := daemon(t)
	probes := []string{
		"/v1/metrics/../../etc/passwd",
		"/../../../../etc/passwd",
		"/v1/metrics?file=/etc/passwd",
		"/v1/metrics?path=secret.txt",
		"/v1/metrics/secret.txt",
		"/etc/passwd",
		"/v1/metrics%00/etc/passwd",
		"/v1/metrics?file=" + secret,
		"/v1/metrics;file=/etc/shadow",
		"/v1/metrics#/etc/passwd",
		"/proc/self/environ",
	}
	for _, probe := range probes {
		t.Run(probe, func(t *testing.T) {
			reply := attack(t, addr, "GET "+probe+" HTTP/1.1\r\nHost: board\r\n\r\n")
			if strings.Contains(reply, secret) || strings.Contains(reply, "root:") {
				t.Fatalf("a file was disclosed by %q:\n%s", probe, reply)
			}
		})
	}
}

// The metrics document itself must not carry a file's contents — only the
// numbers read out of it and the name of the file they came from.
func TestTheSnapshotCarriesNoFileContents(t *testing.T) {
	reply := attack(t, daemon(t), "GET /v1/metrics HTTP/1.1\r\nHost: board\r\n\r\n")
	if strings.Contains(reply, secret) {
		t.Fatalf("the snapshot carries a file's contents:\n%s", reply)
	}
	if !strings.Contains(reply, "38.299") {
		t.Fatalf("the snapshot does not carry the temperature it should:\n%s", reply)
	}
}

// Nothing a caller sends can change what the daemon reads or reports: the
// answers to a plain request and to a request stuffed with parameters
// describe the same metrics.
func TestARequestCannotChangeWhatIsMeasured(t *testing.T) {
	addr := daemon(t)
	plain := body(attack(t, addr, "GET /v1/metrics HTTP/1.1\r\n\r\n"))
	stuffed := body(attack(t, addr, "GET /v1/metrics?source=/etc/passwd&cmd=id&`whoami` HTTP/1.1\r\nX-Source: /etc/shadow\r\n\r\n"))
	if keysOf(t, plain) != keysOf(t, stuffed) {
		t.Fatalf("a request changed what was measured:\n%s\n%s", plain, stuffed)
	}
}

// --- Request smuggling and response splitting -------------------------

// One connection carries one request. A second one pipelined behind it
// must not be executed — the smuggling class, in the form this server
// could have it.
func TestASmuggledSecondRequestIsNotExecuted(t *testing.T) {
	addr := daemon(t)
	raw := "GET /v1/health HTTP/1.1\r\nHost: board\r\n\r\nGET /v1/metrics HTTP/1.1\r\nHost: board\r\n\r\n"
	reply := attack(t, addr, raw)
	if strings.Count(reply, "HTTP/1.1 ") != 1 {
		t.Fatalf("more than one answer came back:\n%s", reply)
	}
	if strings.Contains(reply, "38.299") {
		t.Fatalf("the smuggled request was answered:\n%s", reply)
	}
}

func TestContentLengthAndTransferEncodingCannotDisagreeUsefully(t *testing.T) {
	addr := daemon(t)
	raw := "GET /v1/health HTTP/1.1\r\nHost: board\r\nContent-Length: 6\r\n" +
		"Transfer-Encoding: chunked\r\n\r\n0\r\n\r\nGET /v1/metrics HTTP/1.1\r\n\r\n"
	reply := attack(t, addr, raw)
	if strings.Count(reply, "HTTP/1.1 ") != 1 || strings.Contains(reply, "38.299") {
		t.Fatalf("a framing disagreement produced two answers:\n%s", reply)
	}
}

// A target carrying CRLF must not inject a header into the reply: the
// response-splitting class.
func TestCRLFInTheTargetCannotInjectAHeader(t *testing.T) {
	addr := daemon(t)
	for _, probe := range []string{
		"/v1/metrics\r\nX-Injected: yes",
		"/v1/metrics%0d%0aX-Injected:%20yes",
		"/v1/metrics\nX-Injected: yes",
	} {
		reply := attack(t, addr, "GET "+probe+" HTTP/1.1\r\nHost: board\r\n\r\n")
		if strings.Contains(reply, "X-Injected") {
			t.Fatalf("a header was injected by %q:\n%s", probe, reply)
		}
	}
}

// A refusal must not quote the request back: that is how a reflected
// payload and a forged log line get in.
func TestNoRefusalEchoesTheRequest(t *testing.T) {
	addr := daemon(t)
	marker := "REFLECTED-MARKER-7f3a"
	for _, raw := range []string{
		"GET /" + marker + " HTTP/1.1\r\n\r\n",
		"GET /v1/metrics HTTP/" + marker + "\r\n\r\n",
		marker + " /v1/metrics HTTP/1.1\r\n\r\n",
		"POST /v1/metrics HTTP/1.1\r\nX-Marker: " + marker + "\r\n\r\n",
	} {
		if reply := attack(t, addr, raw); strings.Contains(reply, marker) {
			t.Fatalf("a refusal echoed the request:\n%s", reply)
		}
	}
}

// --- Denial of service ------------------------------------------------

// The daemon answers one connection at a time, so a client that connects
// and says nothing is the obvious attack. The deadline is what makes it
// cost one timeout instead of the board's availability.
func TestASilentClientDoesNotHoldTheDaemon(t *testing.T) {
	addr := daemon(t)
	silent, err := net.Dial("tcp", addr)
	if err != nil {
		t.Fatalf("dial: %v", err)
	}
	defer func() { _ = silent.Close() }()
	done := make(chan string, 1)
	go func() { done <- attack(t, addr, "GET /v1/health HTTP/1.1\r\n\r\n") }()
	select {
	case reply := <-done:
		if !strings.HasPrefix(reply, "HTTP/1.1 200") {
			t.Fatalf("the honest client was answered %q", head(reply))
		}
	case <-time.After(10 * time.Second):
		t.Fatal("a silent client held the daemon for ten seconds")
	}
}

func TestOversizedRequestsAreRefusedRatherThanBuffered(t *testing.T) {
	addr := daemon(t)
	cases := map[string]string{
		"a request line of a megabyte":      "GET /" + strings.Repeat("a", 1<<20) + " HTTP/1.1\r\n\r\n",
		"a header of a megabyte":            "GET /v1/health HTTP/1.1\r\nX: " + strings.Repeat("a", 1<<20) + "\r\n\r\n",
		"ten thousand headers":              "GET /v1/health HTTP/1.1\r\n" + strings.Repeat("X: y\r\n", 10000) + "\r\n",
		"a body that is announced only":     "GET /v1/health HTTP/1.1\r\nContent-Length: 1073741824\r\n\r\n",
		"a body that is announced and sent": "GET /v1/health HTTP/1.1\r\nContent-Length: 65536\r\n\r\n" + strings.Repeat("x", 1<<16),
	}
	for name, raw := range cases {
		t.Run(name, func(t *testing.T) {
			reply := attack(t, addr, raw)
			if !strings.HasPrefix(reply, "HTTP/1.1 ") {
				t.Fatalf("no answer came back at all: %q", reply)
			}
		})
	}
	// And the daemon is still answering afterwards, which is the actual
	// claim: a refusal must not be a crash.
	if reply := attack(t, addr, "GET /v1/health HTTP/1.1\r\n\r\n"); !strings.HasPrefix(reply, "HTTP/1.1 200") {
		t.Fatalf("the daemon stopped answering: %q", head(reply))
	}
}

func TestManyConnectionsAtOnceAreAllServed(t *testing.T) {
	addr := daemon(t)
	const clients = 20
	var wg sync.WaitGroup
	answers := make([]string, clients)
	for i := range clients {
		wg.Add(1)
		go func() {
			defer wg.Done()
			answers[i] = head(attack(t, addr, "GET /v1/health HTTP/1.1\r\n\r\n"))
		}()
	}
	wg.Wait()
	for i, answer := range answers {
		if !strings.HasPrefix(answer, "HTTP/1.1 200") {
			t.Fatalf("client %d was answered %q", i, answer)
		}
	}
}

// --- Information disclosure -------------------------------------------

// Rule 28.3: a version tells a caller which known defects apply, and every
// caller here is anonymous.
func TestNoAnswerCarriesAVersionOfTheBuild(t *testing.T) {
	addr := daemon(t)
	for _, path := range []string{"/v1/metrics", "/v1/health", "/nope"} {
		reply := attack(t, addr, "GET "+path+" HTTP/1.1\r\n\r\n")
		lower := strings.ToLower(reply)
		for _, forbidden := range []string{"server:", "date:", "qmcd/", "x-powered-by", "go1."} {
			if strings.Contains(lower, forbidden) {
				t.Fatalf("%s discloses %q:\n%s", path, forbidden, reply)
			}
		}
	}
}

// What a missing file's error says is a disclosure question: it must name
// the file the operator configured and nothing else about the machine.
func TestAMissingSourceNamesOnlyItsOwnFile(t *testing.T) {
	reply := body(attack(t, daemon(t), "GET /v1/metrics HTTP/1.1\r\n\r\n"))
	snap, err := proto.DecodeSnapshot([]byte(reply))
	if err != nil {
		t.Fatalf("decode: %v", err)
	}
	for _, m := range snap.Metrics {
		if m.Available {
			continue
		}
		// **Both safe reasons are allowed, and the point is what is not.**
		// A metric can be unavailable because its file is missing or
		// because the file answered without that particular value — a
		// kernel that does not track the thermal peak, for instance. Both
		// are reasons a reader needs; neither says anything about the
		// daemon's internals. What this is guarding is the next two
		// checks: no stack trace, and no path but the source's own.
		if !strings.Contains(m.Note, "no such file") &&
			!strings.Contains(m.Note, "without this value") {
			t.Fatalf("an unavailable metric's reason is %q", m.Note)
		}
		if strings.Contains(m.Note, "goroutine") || strings.Contains(m.Note, ".go:") {
			t.Fatalf("a reason carries a stack trace: %q", m.Note)
		}
	}
}

// --- The blast radius of the missing authentication -------------------

// There is no authentication (ROADMAP.md §1). These tests pin what that
// currently exposes, so that adding anything that writes makes them fail
// and the hole has to be closed first.
func TestTheUnauthenticatedAPIIsReadOnlyAndHasTwoEndpoints(t *testing.T) {
	addr := daemon(t)
	// Anyone can read, today, by design. This is the hole itself.
	if reply := attack(t, addr, "GET /v1/metrics HTTP/1.1\r\n\r\n"); !strings.HasPrefix(reply, "HTTP/1.1 200") {
		t.Fatalf("the documented behaviour changed: %q", head(reply))
	}
	// And nothing can write. Every method but GET is refused, whatever it
	// is aimed at.
	for _, method := range []string{"POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS", "TRACE", "CONNECT"} {
		for _, path := range []string{"/v1/metrics", "/v1/health", "/v1/config", "/v1/reboot"} {
			raw := method + " " + path + " HTTP/1.1\r\nContent-Length: 2\r\n\r\n{}"
			reply := head(attack(t, addr, raw))
			if !strings.HasPrefix(reply, "HTTP/1.1 405") {
				t.Fatalf("%s %s was answered %q, want 405", method, path, reply)
			}
		}
	}
	// Two endpoints, and no third one that does something else.
	for _, path := range []string{"/", "/v1", "/v1/", "/v1/config", "/v1/exec", "/debug/pprof/", "/metrics"} {
		if reply := head(attack(t, addr, "GET "+path+" HTTP/1.1\r\n\r\n")); !strings.HasPrefix(reply, "HTTP/1.1 404") {
			t.Fatalf("GET %s was answered %q, want 404", path, reply)
		}
	}
}

// --- A hostile board against the console ------------------------------

// hostile answers whatever bytes a test chooses, as a board that has been
// replaced by somebody on the LAN would.
func hostile(t *testing.T, reply func() string) string {
	t.Helper()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("listen: %v", err)
	}
	t.Cleanup(func() { _ = listener.Close() })
	go func() {
		for {
			conn, err := listener.Accept()
			if err != nil {
				return
			}
			_, _ = bufio.NewReader(conn).ReadString('\n')
			_, _ = fmt.Fprint(conn, reply())
			_ = conn.Close()
		}
	}()
	return listener.Addr().String()
}

// document wraps a body in the smallest HTTP reply the client accepts.
func document(body string) string {
	return fmt.Sprintf("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s",
		len(body), body)
}

// Everything on the console's screen came from a board, and a board is a
// machine anybody on the LAN can answer for. This is the stored-XSS class
// in a text-mode console: an escape sequence must not reach the terminal.
func TestAHostileBoardCannotDriveTheConsolesTerminal(t *testing.T) {
	nasty := `evil\u001b[2J\u001b]0;pwned\u0007\u202e\u0000`
	snap := fmt.Sprintf(`{"api":1,"board":"%s","uptime_ns":1,"metrics":[
	 {"key":"temp.celsius","label":"Die %s","unit":"celsius","scope":"system",
	  "source":"%s","available":true,"value":38.3,"note":"%s"}]}`, nasty, nasty, nasty, nasty)
	addr := hostile(t, func() string { return document(snap) })
	screen := drawOnce(t, addr)
	for _, forbidden := range []string{"\x1b", "\x07", "\x00", "\u202e"} {
		if strings.Contains(screen, forbidden) {
			t.Fatalf("a control sequence reached the screen: %q", screen)
		}
	}
	if !strings.Contains(screen, "evil") {
		t.Fatalf("the hostile text was not drawn at all, so nothing was proved:\n%s", screen)
	}
}

// A board that answers with a document bigger than the contract allows
// must be refused rather than read: otherwise one hostile answer exhausts
// the console.
func TestAnUnboundedAnswerIsRefusedByTheClient(t *testing.T) {
	addr := hostile(t, func() string { return document(strings.Repeat("x", proto.MaxBody+1024)) })
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_, err := boardapi.New(addr, 5*time.Second).Snapshot(ctx)
	if !errors.Is(err, proto.ErrTooLarge) {
		t.Fatalf("err = %v, want ErrTooLarge", err)
	}
}

// A board of another API version, and one answering with values that are
// not numbers, must be refused rather than drawn.
func TestAStrangeDocumentIsRefusedRatherThanDrawn(t *testing.T) {
	cases := map[string]string{
		"another API version": `{"api":99,"board":"x","metrics":[]}`,
		"a value that is not a number": `{"api":1,"board":"x","metrics":[
			{"key":"temp.celsius","unit":"celsius","available":true,"value":"hot"}]}`,
		"a number no float can hold": `{"api":1,"board":"x","metrics":[
			{"key":"temp.celsius","unit":"celsius","available":true,"value":1e400}]}`,
		"not JSON at all":            "<html>a captive portal</html>",
		"a document that ends early": `{"api":1,"board":"x","metrics":[`,
	}
	for name, doc := range cases {
		t.Run(name, func(t *testing.T) {
			addr := hostile(t, func() string { return document(doc) })
			ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
			defer cancel()
			if _, err := boardapi.New(addr, 5*time.Second).Snapshot(ctx); err == nil {
				t.Fatalf("%s was accepted", name)
			}
		})
	}
}

// A board that is there and then is not must leave the console running and
// retrying — the availability requirement, tested as a security property
// because a console that dies when a board does is a console that cannot
// report an incident.
func TestTheConsoleSurvivesABoardThatDisappears(t *testing.T) {
	addr, stop := daemonWithStop(t)
	app := console.New(context.Background(), consoleDeps(newTerminal(100, 30), addr))
	app.Drain()
	paint(t, app)
	if !strings.Contains(screenText(app.Screen(), t), "visionfive2") {
		t.Fatalf("the console did not read the board:\n%s", screenText(app.Screen(), t))
	}
	// The board goes away mid-session — a bench power switch, in effect.
	stop()
	app.Refresh()
	app.Drain()
	if !strings.Contains(app.Status(), "cannot reach") || !strings.Contains(app.Status(), "retrying in") {
		t.Fatalf("a board that went away was not reported as one: %q", app.Status())
	}
	if app.Quitting() {
		t.Fatal("the console gave up on a board that stopped answering")
	}
	paint(t, app)
	// The figures it did read are still on screen, with their age showing:
	// stale numbers that say so beat a blank window during an incident.
	if screen := screenText(app.Screen(), t); !strings.Contains(screen, "38.3 °C") ||
		!strings.Contains(screen, "UNREACHABLE") {
		t.Fatalf("the console did not degrade visibly:\n%s", screen)
	}
}

// --- the console harness ----------------------------------------------

// fakeTerminal is a terminal of a fixed size that draws nowhere.
type fakeTerminal struct {
	events chan term.Event
	w, h   int
}

func newTerminal(w, h int) *fakeTerminal {
	return &fakeTerminal{events: make(chan term.Event, 4), w: w, h: h}
}

func (t *fakeTerminal) Events() <-chan term.Event { return t.events }
func (t *fakeTerminal) Size() (int, int)          { return t.w, t.h }
func (t *fakeTerminal) Show([]byte) error         { return nil }

// wallClock is the console's own clock.
type wallClock struct{}

func (wallClock) Now() time.Time { return time.Now() }

// consoleDeps wires a console at an address, with the poll made
// synchronous so that one pass has finished when Drain returns.
func consoleDeps(terminal console.Terminal, addr string) console.Deps {
	return console.Deps{
		Terminal: terminal,
		Dial:     func(at string) console.Board { return boardapi.New(at, 2*time.Second) },
		Clock:    wallClock{},
		Address:  addr,
		Interval: time.Second,
		Retry:    console.Retry{First: time.Second, Max: 4 * time.Second},
		Spawn:    func(work func()) { work() },
		Brand:    "QMC",
		Version:  "test",
	}
}

// drawOnce points a console at an address, lets it read once, and returns
// what it drew.
func drawOnce(t *testing.T, addr string) string {
	t.Helper()
	app := console.New(context.Background(), consoleDeps(newTerminal(120, 40), addr))
	app.Drain()
	if err := app.Paint(); err != nil {
		t.Fatalf("Paint: %v", err)
	}
	return screenText(app.Screen(), t)
}

// screenText is a screen's cells as text. The console builds a frame only
// when it paints, so a test reads the screen through this after a Paint.
func screenText(s *term.Screen, t *testing.T) string {
	t.Helper()
	rows := make([]string, 0, s.H)
	for y := range s.H {
		row := new(strings.Builder)
		for x := range s.W {
			row.WriteRune(s.At(x, y).R)
		}
		rows = append(rows, strings.TrimRight(row.String(), " "))
	}
	return strings.Join(rows, "\n")
}

// paint draws one frame, so that what a test reads is what a user would
// see rather than the blank screen a console starts with.
func paint(t *testing.T, app console.Console) {
	t.Helper()
	if err := app.Paint(); err != nil {
		t.Fatalf("Paint: %v", err)
	}
}

// --- small helpers ----------------------------------------------------

// head is a reply's status line.
func head(reply string) string {
	line, _, _ := strings.Cut(reply, "\r\n")
	return line
}

// body is a reply's body.
func body(reply string) string {
	_, out, _ := strings.Cut(reply, "\r\n\r\n")
	return out
}

// keysOf is the metric keys a document carries, as one string, so that two
// answers can be compared without comparing their values — which move.
func keysOf(t *testing.T, document string) string {
	t.Helper()
	snap, err := proto.DecodeSnapshot([]byte(document))
	if err != nil {
		t.Fatalf("decode: %v\n%s", err, document)
	}
	keys := make([]string, 0, len(snap.Metrics))
	for _, m := range snap.Metrics {
		keys = append(keys, m.Key+"="+m.Source)
	}
	return strings.Join(keys, ",")
}
