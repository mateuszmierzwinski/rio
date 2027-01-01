package main

import (
	"errors"
	"net/netip"
	"strings"
	"testing"
)

func TestTheKernelsWordOfTheGateIsRead(t *testing.T) {
	g := parseGate("portal: on\ninterface: wlan0\naddress: 10.42.3.1\nadmitted: 10.42.3.12 10.42.3.13 nonsense\nheld: 7\n")
	if !g.on || g.address.String() != "10.42.3.1" || len(g.admitted) != 2 || g.guests().String() != "10.42.3.0/24" {
		t.Fatalf("%+v", g)
	}
	if !g.isGuest(netip.MustParseAddr("10.42.3.200")) || g.isGuest(netip.MustParseAddr("10.42.4.1")) || !g.isAdmitted(netip.MustParseAddr("10.42.3.13")) {
		t.Fatal("guests and the admitted")
	}
	for _, off := range []string{"", "portal: off\ninterface: -\naddress: 0.0.0.0\n", "portal: on\naddress: 0.0.0.0\n", "portal: on\n"} {
		if g := parseGate(off); g.on || g.isGuest(netip.MustParseAddr("10.42.3.12")) || g.guests().IsValid() {
			t.Errorf("%q was read as a gate that is on", off)
		}
	}
}

func TestQueriesThatAreNoneAreNotAnswered(t *testing.T) {
	address := netip.MustParseAddr("10.42.3.1")
	answered := append([]byte{}, aQuery(1)...)
	answered[2] |= 0x80 // an answer, not a query
	two := append([]byte{}, aQuery(1)...)
	two[5] = 2                                                                          // two questions
	pointer := append([]byte{0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0}, 0xc0, 12, 0, 1, 0, 1) // a name that points at itself
	cases := map[string][]byte{
		"nothing": nil, "a head alone": aQuery(1)[:12], "cut in its name": aQuery(1)[:18], "cut before its kind": aQuery(1)[:len(aQuery(1))-3],
		"an answer": answered, "two questions": two, "a pointer for a name": pointer, "too long": make([]byte, 513),
	}
	for name, query := range cases {
		if _, err := welcomeAnswer(query, address); !errors.Is(err, errNotAQuery) {
			t.Errorf("%s: %v", name, err)
		}
	}
	if _, err := welcomeAnswer(aQuery(1), netip.MustParseAddr("fe80::1")); !errors.Is(err, errNotAQuery) {
		t.Fatal("an IPv6 welcome address was given as an IPv4 one")
	}
}

func TestTheNetworksOwnNameServiceIsFoundAndNeverThisComputer(t *testing.T) {
	own := netip.MustParseAddr("10.42.3.1")
	cases := map[string]string{
		"nameserver 192.0.2.53\n":                                 "192.0.2.53:53",
		"# comment\nnameserver 10.42.3.1\nnameserver 192.0.2.9\n": "192.0.2.9:53",
		"nameserver 127.0.0.1\n":                                  "",
		"nameserver not-an-address\nsearch lan\n":                 "",
		"": "",
	}
	for text, want := range cases {
		if got := upstreamOf(text, own); got != want {
			t.Errorf("%q: %q, wanted %q", text, got, want)
		}
	}
}

func TestTheOwnersWordsAreCleanedAndCut(t *testing.T) {
	if got := welcomeWords("  Hello\x1b[31m\x00 there\n\tfriend  \n"); got != "Hello[31m there\nfriend" {
		t.Fatalf("%q", got)
	}
	if got := welcomeWords(strings.Repeat("x", 5000)); len(got) != welcomeMost {
		t.Fatalf("%d characters were kept", len(got))
	}
	if hostOf("10.42.3.1:80") != "10.42.3.1" || hostOf("example.com") != "example.com" {
		t.Fatal("a host without its port")
	}
}

func BenchmarkParseGate(b *testing.B) {
	for b.Loop() {
		parseGate("portal: on\ninterface: wlan0\naddress: 10.42.3.1\nadmitted: 10.42.3.12\n")
	}
}

func BenchmarkWelcomeAnswer(b *testing.B) {
	query, address := aQuery(1), netip.MustParseAddr("10.42.3.1")
	for b.Loop() {
		_, _ = welcomeAnswer(query, address)
	}
}

func BenchmarkQuestionEnd(b *testing.B) {
	query := aQuery(1)
	for b.Loop() {
		questionEnd(query)
	}
}

func BenchmarkUpstreamOf(b *testing.B) {
	own := netip.MustParseAddr("10.42.3.1")
	for b.Loop() {
		upstreamOf("nameserver 192.0.2.53\n", own)
	}
}

func BenchmarkWelcomeWords(b *testing.B) {
	for b.Loop() {
		welcomeWords("Welcome to our house.")
	}
}
