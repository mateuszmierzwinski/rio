package main

// The welcome page against what has gone wrong in captive portals and
// small name services before (CLAUDE.md, Rule 25), each tried as an attacker would.

import (
	"io"
	"log"
	"net/http"
	"net/netip"
	"strings"
	"testing"
)

// An open redirect (the portal sends a guest wherever a crafted request
// says, so a link to the portal is a link to anywhere): the way to the page
// is this computer's own address and nothing of the request.
func TestTheRedirectNeverGoesWhereTheRequestSays(t *testing.T) {
	g := openGate()
	for _, asked := range [][2]string{
		{"evil.example", "/"}, {"evil.example", "//evil.example/%2f.."}, {"10.42.3.1@evil.example", "/x"},
		{"10.42.3.1", "/?next=http://evil.example"}, {"10.42.3.1", "/\\evil.example"},
	} {
		answer := ask(g, "", http.MethodGet, guest, asked[0], asked[1])
		if where := answer.Header().Get("Location"); answer.Code == http.StatusFound && where != "http://10.42.3.1/" {
			t.Errorf("%s%s sent the guest to %q", asked[0], asked[1], where)
		}
		if strings.Contains(answer.Body.String(), "evil.example") {
			t.Errorf("%s%s: the request's words are on the page", asked[0], asked[1])
		}
	}
}

// Admission by a forged word (a header that names another computer): only
// the address the request came from is let through, and headers that claim
// another are not believed.
func TestOnlyTheAddressThatAskedIsLetThrough(t *testing.T) {
	g := openGate()
	answer := ask(g, "", http.MethodPost, guest, "10.42.3.1", pathAccept+"?ip=10.42.3.99")
	if answer.Code != http.StatusOK || len(g.state.admitted) != 1 || g.state.admitted[0].String() != guest {
		t.Fatalf("admitted %v", g.state.admitted)
	}
}

// The name service as an amplifier or a poisoner for the house's network
// (dnsmasq's long history): it answers nobody outside the gated network,
// and an answer is at most sixteen bytes longer than its query.
func TestTheNameServiceGivesNothingToStrangersAndLittleToGuests(t *testing.T) {
	g := openGate()
	n := newNames(g, &fixedResolver{}, log.New(io.Discard, "", 0))
	if n.answerFor(aQuery(1), netip.MustParseAddr(stranger)) != nil {
		t.Fatal("a stranger was answered")
	}
	if answer := n.answerFor(aQuery(1), netip.MustParseAddr(guest)); len(answer) > len(aQuery(1))+16 {
		t.Fatalf("a query of %d bytes got %d back", len(aQuery(1)), len(answer))
	}
	for cut := 0; cut < len(aQuery(1)); cut++ {
		_ = n.answerFor(aQuery(1)[:cut], netip.MustParseAddr(guest)) // every cut of a query: none may crash the service
	}
}
