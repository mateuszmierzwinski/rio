package proto

import (
	"bufio"
	"strings"
	"testing"
)

// A path may contain spaces, and the board's own card has a file whose name
// does — so only PUT, which has a trailing size, splits from the right.
// Getting that backwards makes every such path a protocol error.
func TestAPathWithSpacesSurvives(t *testing.T) {
	req, err := ParseRequest("GET /2026-09-12 20-49-06.mp4\n")
	if err != nil {
		t.Fatalf("GET with spaces: %v", err)
	}
	if req.Path != "/2026-09-12 20-49-06.mp4" {
		t.Fatalf("path came back as %q", req.Path)
	}
	put, err := ParseRequest("PUT /a file with spaces 1234\n")
	if err != nil {
		t.Fatalf("PUT with spaces: %v", err)
	}
	if put.Path != "/a file with spaces" || put.Size != 1234 {
		t.Fatalf("PUT split as %q / %d", put.Path, put.Size)
	}
}

// A size the server would have to trust must be bounded, or one client can
// make it wait for ever on bytes that never come.
func TestAnAbsurdPutSizeIsRefused(t *testing.T) {
	for _, line := range []string{
		"PUT /x 999999999999",
		"PUT /x -1",
		"PUT /x notanumber",
		"PUT /x",
	} {
		if _, err := ParseRequest(line); err == nil {
			t.Fatalf("%q was accepted", line)
		}
	}
}

func TestACommandWithoutAPathIsRefused(t *testing.T) {
	for _, line := range []string{"GET", "LIST ", "STAT"} {
		if _, err := ParseRequest(line); err == nil {
			t.Fatalf("%q was accepted", line)
		}
	}
}

// PING is the one command with no path, because it has to be answerable when
// the filesystem is the thing under suspicion.
func TestPingNeedsNoPath(t *testing.T) {
	req, err := ParseRequest("PING\n")
	if err != nil || req.Verb != CmdPing {
		t.Fatalf("PING parsed as %+v, %v", req, err)
	}
}

// A refusal is carried back as what the server said, distinct from a
// transport failure: one means the command was understood and declined,
// which is information.
func TestARemoteErrorIsDistinguishable(t *testing.T) {
	_, err := ReadReply(bufio.NewReader(strings.NewReader("ERR no such file\n")))
	var remote *ErrRemote
	if err == nil {
		t.Fatal("an ERR reply read as success")
	}
	if !strings.Contains(err.Error(), "no such file") {
		t.Fatalf("the message was lost: %v", err)
	}
	if ok := asRemote(err, &remote); !ok {
		t.Fatalf("a refusal did not come back as ErrRemote: %T", err)
	}
}

func asRemote(err error, out **ErrRemote) bool {
	e, ok := err.(*ErrRemote)
	if ok {
		*out = e
	}
	return ok
}

// A newline in a message would be read as the start of a payload, so it must
// not survive into the wire form.
func TestAnErrorMessageStaysOneLine(t *testing.T) {
	var b strings.Builder
	if err := WriteErr(&b, "first\nsecond"); err != nil {
		t.Fatal(err)
	}
	if strings.Count(b.String(), "\n") != 1 {
		t.Fatalf("the message spanned lines: %q", b.String())
	}
}

func TestAnUnintelligibleReplyIsNotSuccess(t *testing.T) {
	if _, err := ReadReply(bufio.NewReader(strings.NewReader("MAYBE\n"))); err == nil {
		t.Fatal("a reply that is neither OK nor ERR read as success")
	}
}
