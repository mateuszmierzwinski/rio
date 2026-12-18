package control

import (
	"bufio"
	"bytes"
	"strings"
	"testing"
)

func TestARequestRoundTrips(t *testing.T) {
	var buf bytes.Buffer
	if err := Encode(&buf, Request{Op: OpStart, Name: "httpd"}); err != nil {
		t.Fatalf("Encode: %v", err)
	}
	got, err := DecodeRequest(bufio.NewReader(&buf))
	if err != nil {
		t.Fatalf("DecodeRequest: %v", err)
	}
	if got.Op != OpStart || got.Name != "httpd" {
		t.Fatalf("round trip gave %+v", got)
	}
}

func TestAResponseRoundTrips(t *testing.T) {
	var buf bytes.Buffer
	want := Response{Services: []Status{{Name: "httpd", State: "ready", PID: 42, Ready: true,
		Restarts: 2, LastExit: 1, Detail: "needs net, which is masked"}}}
	if err := EncodeResponse(&buf, want); err != nil {
		t.Fatalf("EncodeResponse: %v", err)
	}
	got, err := DecodeResponse(bufio.NewReader(&buf))
	if err != nil {
		t.Fatalf("DecodeResponse: %v", err)
	}
	if len(got.Services) != 1 || got.Services[0] != want.Services[0] {
		t.Fatalf("round trip gave %+v", got.Services)
	}
}

// Every rejection, because this is the surface anything that can open the
// socket can reach, and init must survive all of it.
func TestMalformedRequestsAreRefused(t *testing.T) {
	for _, c := range []struct{ name, line, wantIn string }{
		{"not JSON at all", "hello\n", "malformed"},
		{"JSON that is not an object", "[1,2,3]\n", "malformed"},
		{"an unknown verb", `{"op":"detonate"}` + "\n", "unknown op"},
		{"an empty verb", `{"op":""}` + "\n", "unknown op"},
		{"start with no name", `{"op":"start"}` + "\n", "needs a service name"},
		{"stop with no name", `{"op":"stop"}` + "\n", "needs a service name"},
	} {
		t.Run(c.name, func(t *testing.T) {
			_, err := DecodeRequest(bufio.NewReader(strings.NewReader(c.line)))
			if err == nil {
				t.Fatalf("accepted %s", c.name)
			}
			if !strings.Contains(err.Error(), c.wantIn) {
				t.Fatalf("error %q does not mention %q", err, c.wantIn)
			}
		})
	}
}

// list needs no name, which is the one verb that does not.
func TestListNeedsNoName(t *testing.T) {
	got, err := DecodeRequest(bufio.NewReader(strings.NewReader(`{"op":"list"}` + "\n")))
	if err != nil || got.Op != OpList {
		t.Fatalf("list = %+v, %v", got, err)
	}
}

// **The denial-of-service case.** A client that sends a very long line with
// no newline must be refused rather than allocated for: init is PID 1, and
// an init that anything with socket access can make exhaust memory is an
// init that can be killed.
func TestAnEnormousLineIsRefusedRatherThanAllocated(t *testing.T) {
	huge := strings.Repeat("x", MaxLine+1024)
	_, err := DecodeRequest(bufio.NewReader(strings.NewReader(huge)))
	if err == nil {
		t.Fatal("an over-long line was accepted")
	}
	if !strings.Contains(err.Error(), "refused") {
		t.Fatalf("error = %q, want it to say the line was refused", err)
	}
}

// A closed connection is an ordinary end, not a malformed request: rc exits
// after one exchange and init must not log that as an error.
func TestAClosedConnectionIsNotAnError(t *testing.T) {
	_, err := DecodeRequest(bufio.NewReader(strings.NewReader("")))
	if err == nil {
		t.Fatal("an empty stream decoded as a request")
	}
	if strings.Contains(err.Error(), "malformed") {
		t.Fatalf("a closed connection was reported as malformed: %v", err)
	}
}

// The four symlink-only verbs are deliberately not in the protocol: they
// work with init not running, so rc does them itself.
func TestTheSymlinkVerbsAreNotInTheProtocol(t *testing.T) {
	for _, op := range []string{"enable", "disable", "mask", "unmask"} {
		if known(op) {
			t.Fatalf("%q is in the protocol; it should be rc's own work", op)
		}
	}
}

func BenchmarkDecodeRequest(b *testing.B) {
	line := `{"op":"status","name":"httpd"}` + "\n"
	for b.Loop() {
		_, _ = DecodeRequest(bufio.NewReader(strings.NewReader(line)))
	}
}

func BenchmarkEncodeResponse(b *testing.B) {
	resp := Response{Services: []Status{{Name: "httpd", State: "ready", PID: 42}}}
	for b.Loop() {
		_ = EncodeResponse(&bytes.Buffer{}, resp)
	}
}
