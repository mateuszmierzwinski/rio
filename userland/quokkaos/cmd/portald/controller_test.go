package main

import (
	"errors"
	"net/http"
	"net/http/httptest"
	"net/netip"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"
)

// fakeGate is the kernel's gate in memory.
type fakeGate struct {
	state  gateState
	full   bool
	admits int
}

func (f *fakeGate) State() gateState { return f.state }

func (f *fakeGate) Admit(computer netip.Addr) error {
	if f.full {
		return errGateRefused
	}
	f.admits++
	f.state.admitted = append(f.state.admitted, computer)
	return nil
}

const (
	guest    = "10.42.3.12"
	stranger = "192.168.1.77"
)

func openGate() *fakeGate {
	return &fakeGate{state: gateState{on: true, address: netip.MustParseAddr("10.42.3.1")}}
}

// ask asks the door for something as the computer at `from`.
func ask(g gate, words, method, from, host, path string) *httptest.ResponseRecorder {
	gin.SetMode(gin.TestMode)
	router := gin.New()
	newController(g, func() string { return words }).plug(router)
	request := httptest.NewRequest(method, "http://"+host+path, nil)
	request.RemoteAddr = from + ":40000"
	answer := httptest.NewRecorder()
	router.ServeHTTP(answer, request)
	return answer
}

func TestAGuestIsSentToThePageWhateverTheyAskedFor(t *testing.T) {
	g := openGate()
	for _, asked := range [][2]string{
		{"connectivitycheck.gstatic.com", "/generate_204"}, {"captive.apple.com", "/hotspot-detect.html"},
		{"example.com", "/"}, {"10.42.3.1", "/some/page"},
	} {
		answer := ask(g, "", http.MethodGet, guest, asked[0], asked[1])
		if answer.Code != http.StatusFound || answer.Header().Get("Location") != "http://10.42.3.1/" {
			t.Errorf("%s%s: %d to %q", asked[0], asked[1], answer.Code, answer.Header().Get("Location"))
		}
	}
}

func TestThePageIsRIOsWithItsLogoAndAWayIn(t *testing.T) {
	g := openGate()
	answer := ask(g, "", http.MethodGet, guest, "10.42.3.1", "/")
	body := answer.Body.String()
	if answer.Code != http.StatusOK || !strings.Contains(answer.Header().Get("Content-Type"), "text/html") || answer.Header().Get("Cache-Control") != "no-store" {
		t.Fatalf("%d %v", answer.Code, answer.Header())
	}
	for _, want := range []string{"Welcome", "RIO OS", `src="/rio-portal/logo.webp"`, `action="/rio-portal/accept"`, "Connect"} {
		if !strings.Contains(body, want) {
			t.Errorf("the page lacks %q", want)
		}
	}
	logo := ask(g, "", http.MethodGet, guest, "10.42.3.1", pathLogo)
	if logo.Code != http.StatusOK || logo.Header().Get("Content-Type") != "image/webp" || !strings.HasPrefix(logo.Body.String(), "RIFF") {
		t.Fatalf("the logo: %d %s", logo.Code, logo.Header().Get("Content-Type"))
	}
}

func TestPressingConnectLetsThatGuestThroughAndOnlyThatOne(t *testing.T) {
	g := openGate()
	answer := ask(g, "", http.MethodPost, guest, "10.42.3.1", pathAccept)
	if answer.Code != http.StatusOK || !strings.Contains(answer.Body.String(), "You are connected") || g.admits != 1 {
		t.Fatalf("%d, admitted %d", answer.Code, g.admits)
	}
	if !g.state.isAdmitted(netip.MustParseAddr(guest)) || g.state.isAdmitted(netip.MustParseAddr("10.42.3.13")) {
		t.Fatalf("admitted: %v", g.state.admitted)
	}
	if again := ask(g, "", http.MethodGet, guest, "10.42.3.1", "/"); !strings.Contains(again.Body.String(), "You are connected") {
		t.Fatal("a guest who is through is asked to connect again")
	}
	if other := ask(g, "", http.MethodGet, "10.42.3.13", "10.42.3.1", "/"); !strings.Contains(other.Body.String(), "Connect</button>") {
		t.Fatal("another guest is told they are connected")
	}
	g.full = true
	if full := ask(g, "", http.MethodPost, "10.42.3.14", "10.42.3.1", pathAccept); full.Code != http.StatusServiceUnavailable {
		t.Fatalf("no room at the gate: %d", full.Code)
	}
}

func TestTheOwnersWordsAreShownAsPlainText(t *testing.T) {
	g := openGate()
	answer := ask(g, "Welcome to the <b>Smiths</b>.\n<script>alert(1)</script>", http.MethodGet, guest, "10.42.3.1", "/")
	body := answer.Body.String()
	if strings.Contains(body, "<script>alert") || strings.Contains(body, "<b>Smiths") || !strings.Contains(body, "&lt;b&gt;Smiths&lt;/b&gt;") {
		t.Fatalf("the owner's words reached the page as markup:\n%s", body)
	}
}

func TestNobodyButAGuestIsAnswered(t *testing.T) {
	g := openGate()
	for _, from := range []string{stranger, "10.42.4.12", "127.0.0.1"} {
		for _, path := range []string{"/", pathLogo, "/anything"} {
			if answer := ask(g, "", http.MethodGet, from, "10.42.3.1", path); answer.Code != http.StatusNotFound {
				t.Errorf("%s asked for %s: %d", from, path, answer.Code)
			}
		}
		if answer := ask(g, "", http.MethodPost, from, "10.42.3.1", pathAccept); answer.Code != http.StatusNotFound || g.admits != 0 {
			t.Errorf("%s pressed Connect: %d", from, answer.Code)
		}
	}
	off := &fakeGate{}
	if answer := ask(off, "", http.MethodGet, guest, "10.42.3.1", "/"); answer.Code != http.StatusNotFound {
		t.Fatalf("with the gate off: %d", answer.Code)
	}
	if answer := ask(g, "", http.MethodDelete, guest, "10.42.3.1", "/"); answer.Code != http.StatusMethodNotAllowed {
		t.Fatalf("a request that is no reading: %d", answer.Code)
	}
}

func TestTheGatesFileIsReadAndWritten(t *testing.T) {
	path := t.TempDir() + "/portal"
	p := procGate{path: path}
	if p.State().on {
		t.Fatal("no file, and the gate is on")
	}
	if err := p.Admit(netip.MustParseAddr(guest)); err != nil {
		t.Fatal(err)
	}
	if err := (procGate{path: t.TempDir() + "/none/portal"}).Admit(netip.MustParseAddr(guest)); !errors.Is(err, errGateRefused) {
		t.Fatalf("%v", err)
	}
}
