package main

// The print service against what has gone wrong in print servers before
// (CLAUDE.md, Rule 25): each test is written as the attacker would try it,
// through the service's door or as a printer on the network.

import (
	"bytes"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

// CVE-2024-47176 (cups-browsed listened to the whole network and did what
// any packet said): the door is this machine's only, and being on this
// machine's network is not being its administrator.
func TestCVE_2024_47176_TheNetworkIsNotTheAdministrator(t *testing.T) {
	gin.SetMode(gin.TestMode)
	c := newController(nil, fixedToken("the-word"))
	for _, from := range []string{"192.168.1.77:40000", "[2001:db8::1]:40000", "10.42.1.5:631", "nonsense"} {
		g, _ := gin.CreateTestContext(httptest.NewRecorder())
		g.Request = httptest.NewRequest(http.MethodPost, "/", nil)
		g.Request.RemoteAddr = from
		g.Request.Header.Set("Authorization", "Local the-word") // even with the word itself
		if c.isAdmin(g) {
			t.Errorf("a request from %s was taken as the administrator's", from)
		}
	}
	for _, open := range []string{"0.0.0.0:631", "[::]:631", ":631"} {
		if loopbackOnly(open) == nil {
			t.Errorf("the service would listen on %s", open)
		}
	}
}

// CVE-2022-26691 (cupsd took a local certificate that was empty or only
// began like the real one): nothing but the whole word is the word.
func TestCVE_2022_26691_OnlyTheWholeWordIsTheWord(t *testing.T) {
	h := newHouse(t)
	for _, word := range []string{"", " ", "the-wor", "the-wordx", "x the-word", "THE-WORD", "the-word\x00"} {
		post, _ := http.NewRequest(http.MethodPost, h.door.URL+"/admin", bytes.NewReader(about(ipp.OpCupsDeletePrinter, "desk").Encode()))
		post.Header.Set("Content-Type", "application/ipp")
		post.Header["Authorization"] = []string{"Local " + word}
		answer, err := http.DefaultClient.Do(post)
		if err != nil {
			continue // a header Go will not send is not sent
		}
		m, _ := ipp.Decode(answer.Body)
		_ = answer.Body.Close()
		if m.Code != ipp.StatusForbidden {
			t.Errorf("the word %q removed a printer: %#x", word, m.Code)
		}
	}
	gin.SetMode(gin.TestMode)
	none := newController(nil, fixedToken(""))
	g, _ := gin.CreateTestContext(httptest.NewRecorder())
	g.Request = httptest.NewRequest(http.MethodPost, "/", nil)
	g.Request.RemoteAddr = "127.0.0.1:5000"
	g.Request.Header.Set("Authorization", "Local ")
	if none.isAdmin(g) {
		t.Error("a service with no word took no word for it")
	}
}

// CVE-2024-47076, CVE-2024-47175, CVE-2024-47177 (what a printer said of
// itself was written into a file of directives and then run): a printer's
// words are never written to the printers' file and never a command.
func TestCVE_2024_47175_APrintersWordsAreNeverWrittenOrRun(t *testing.T) {
	h := newHouse(t)
	before, _ := os.ReadFile(filepath.Join(h.dir, "printers.conf"))
	described := h.ask(t, about(ipp.OpGetPrinterAttributes, "desk"), nil, "")
	if described.Code != ipp.StatusOK {
		t.Fatalf("%#x", described.Code)
	}
	after, _ := os.ReadFile(filepath.Join(h.dir, "printers.conf"))
	if !bytes.Equal(before, after) || strings.Contains(string(after), "Stand-in") {
		t.Fatalf("what the printer said reached the printers' file:\n%s", after)
	}
	entries, _ := os.ReadDir(h.dir)
	for _, e := range entries {
		if e.Name() != "printers.conf" && e.Name() != "spool" {
			t.Errorf("a file appeared that nobody asked for: %s", e.Name())
		}
	}
}

// CVE-2020-3898, CVE-2023-4504 (a request or a document cut or lied about
// its lengths and the server wrote past its memory): every cut of a real
// request is answered or refused, and the service goes on answering.
func TestCVE_2020_3898_RequestsCutAnywhereAreRefusedWithoutHarm(t *testing.T) {
	h := newHouse(t)
	whole := about(ipp.OpPrintJob, "desk")
	whole.Add(ipp.TagOperation, "job-name", ipp.String(ipp.TagName, "cut"))
	bytesOf := whole.Encode()
	for cut := 0; cut < len(bytesOf); cut++ {
		answer, err := http.Post(h.door.URL+"/", "application/ipp", bytes.NewReader(bytesOf[:cut]))
		if err != nil {
			t.Fatalf("cut at %d: the service stopped answering: %v", cut, err)
		}
		_ = answer.Body.Close()
		if answer.StatusCode != http.StatusBadRequest {
			t.Fatalf("cut at %d: HTTP %d", cut, answer.StatusCode)
		}
	}
	lying := append([]byte{2, 0, 0, 2, 0, 0, 0, 1, 1, 0x42, 0xff, 0xff}, bytes.Repeat([]byte{'A'}, 64)...)
	if answer, _ := http.Post(h.door.URL+"/", "application/ipp", bytes.NewReader(lying)); answer.StatusCode != http.StatusBadRequest {
		t.Fatalf("a name said to be 65535 bytes long: HTTP %d", answer.StatusCode)
	}
	if ok := h.ask(t, about(ipp.OpValidateJob, "desk"), nil, ""); ok.Code != ipp.StatusOK {
		t.Fatal("the service does not answer any more")
	}
}

// Paths in what a program names (a job, a printer) never reach a file's name.
func TestNamesInRequestsAreNeverPaths(t *testing.T) {
	h := newHouse(t)
	for _, name := range []string{"../../etc/passwd", "desk/../../x", "..", "desk%2f..", "a b"} {
		add := ipp.NewRequest(ipp.OpCupsAddPrinter, 1)
		add.Add(ipp.TagOperation, "printer-uri", ipp.String(ipp.TagURI, "ipp://localhost/printers/"+name))
		add.Add(ipp.TagPrinter, "device-uri", ipp.String(ipp.TagURI, "ipp://p/ipp/print"))
		if answer := h.ask(t, add, nil, "the-word"); answer.Code == ipp.StatusOK {
			t.Errorf("a printer named %q was added", name)
		}
	}
	file, _ := os.ReadFile(filepath.Join(h.dir, "printers.conf"))
	if strings.Contains(string(file), "..") || strings.Contains(string(file), "passwd") {
		t.Fatalf("a path is in the printers' file:\n%s", file)
	}
}
