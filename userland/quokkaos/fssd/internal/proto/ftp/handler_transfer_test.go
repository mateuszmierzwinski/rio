package ftp

import (
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestUploadDownload(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(200, "TYPE I")
	if code := c.upload("hello, world", "STOR /pub/greet.txt"); code != 226 {
		t.Fatalf("STOR = %d", code)
	}
	if got := e.readFile(t, "pub", "greet.txt"); got != "hello, world" {
		t.Errorf("stored %q", got)
	}
	if got := c.download("RETR /pub/greet.txt"); got != "hello, world" {
		t.Errorf("RETR = %q", got)
	}
	c.expect(350, "REST 7")
	if got := c.download("RETR /pub/greet.txt"); got != "world" {
		t.Errorf("REST 7 + RETR = %q", got)
	}
	if got := c.download("RETR /pub/greet.txt"); got != "hello, world" {
		t.Error("REST was not cleared after use")
	}
}

func TestResumeUpload(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "big.bin", "0123456789-garbage")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(350, "REST 10")
	if code := c.upload("ABCDEF", "STOR /pub/big.bin"); code != 226 {
		t.Fatalf("REST+STOR = %d", code)
	}
	if got := e.readFile(t, "pub", "big.bin"); got != "0123456789ABCDEF" {
		t.Errorf("resumed file = %q", got)
	}
	if code := c.upload("++", "APPE /pub/big.bin"); code != 226 {
		t.Fatalf("APPE = %d", code)
	}
	if code := c.upload("new", "APPE /pub/fresh.bin"); code != 226 {
		t.Fatalf("APPE new = %d", code)
	}
	if got := e.readFile(t, "pub", "big.bin") + e.readFile(t, "pub", "fresh.bin"); got != "0123456789ABCDEF++new" {
		t.Errorf("appended = %q", got)
	}
}

func TestRestartOffsetRefusals(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "s.txt", "short")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(501, "REST -1")
	c.expect(501, "REST abc")
	c.epsv()
	c.expect(350, "REST 99")
	c.expect(554, "RETR /pub/s.txt")
	c.expect(350, "REST 99")
	c.expect(554, "STOR /pub/s.txt")
	if got := e.readFile(t, "pub", "s.txt"); got != "short" {
		t.Errorf("refused resume changed the file: %q", got)
	}
}

func TestTransferNeedsDataConnection(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(425, "STOR /pub/x")
	c.expect(425, "RETR /pub/x")
	c.expect(501, "RETR")
	if _, err := os.Stat(filepath.Join(e.dirs["pub"], "x")); err == nil {
		t.Error("STOR without a data connection created the file")
	}
}

func TestAbortDuringUpload(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(225, "ABOR")
	d := c.epsv()
	defer func() { _ = d.Close() }()
	c.expect(150, "STOR /pub/partial.bin")
	_, _ = io.WriteString(d, "some bytes, never finished")
	c.expect(426, "ABOR")
	c.read(226)
	if _, err := os.Stat(filepath.Join(e.dirs["pub"], "partial.bin")); err == nil {
		t.Error("aborted STOR left a file")
	}
	c.expect(200, "NOOP")
}

func TestClientDropsUploadDiscardsIt(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "keep.txt", "old")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	d := c.epsv()
	c.expect(150, "STOR /pub/keep.txt")
	_, _ = io.WriteString(d, "new")
	_ = d.(interface{ SetLinger(int) error }).SetLinger(0) // RST, not FIN
	_ = d.Close()
	code, _ := c.readAny()
	if code != 426 && code != 226 {
		t.Fatalf("after reset = %d", code)
	}
	if got := e.readFile(t, "pub", "keep.txt"); code == 426 && got != "old" {
		t.Errorf("a failed upload replaced the file: %q", got)
	}
}

func TestQuitDuringTransfer(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	d := c.epsv()
	defer func() { _ = d.Close() }()
	c.expect(150, "STOR /pub/q.bin")
	c.expect(426, "QUIT")
	c.read(221)
	if !c.closedByServer() {
		t.Error("QUIT left the connection open")
	}
	if strings.Contains(e.readDirNames(t, "pub"), "q.bin") {
		t.Error("QUIT during STOR left a file")
	}
}

// readDirNames lists a share directory directly.
func (e *testEnv) readDirNames(t *testing.T, share string) string {
	t.Helper()
	ents, err := os.ReadDir(e.dirs[share])
	if err != nil {
		t.Fatal(err)
	}
	var names []string
	for _, x := range ents {
		names = append(names, x.Name())
	}
	return strings.Join(names, ",")
}
