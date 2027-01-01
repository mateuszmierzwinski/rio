package main

import (
	"encoding/binary"
	"net/netip"
	"strings"
)

const (
	dnsHead        = 12
	dnsFlagAnswer  = 0x8000
	dnsFlagRecurse = 0x0100
	dnsFlagCanDo   = 0x0080 // recursion is available
	dnsTypeA       = 1
	dnsClassIN     = 1
	dnsLabelMost   = 63
	dnsPacketMost  = 512
	welcomeMost    = 2000 // characters of the owner's words that are shown
)

// parseGate reads the kernel's /proc/net/portal.
func parseGate(text string) gateState {
	var g gateState
	for _, line := range strings.Split(text, "\n") {
		name, value, _ := strings.Cut(line, ":")
		value = strings.TrimSpace(value)
		switch name {
		case "portal":
			g.on = value == "on"
		case "address":
			g.address, _ = netip.ParseAddr(value)
		case "admitted":
			for _, word := range strings.Fields(value) {
				if a, err := netip.ParseAddr(word); err == nil {
					g.admitted = append(g.admitted, a)
				}
			}
		}
	}
	g.on = g.on && g.address.IsValid() && !g.address.IsUnspecified()
	return g
}

// questionEnd finds where a query's one question ends (its name, type and
// class), reading each label within its length: 0 for what is no plain
// query with one question.
func questionEnd(query []byte) int {
	if len(query) < dnsHead || len(query) > dnsPacketMost || binary.BigEndian.Uint16(query[2:])&dnsFlagAnswer != 0 ||
		binary.BigEndian.Uint16(query[4:]) != 1 {
		return 0
	}
	at := dnsHead
	for at < len(query) && query[at] != 0 {
		if query[at] > dnsLabelMost {
			return 0 // a pointer, or no label: not in a question
		}
		at += 1 + int(query[at])
	}
	if at+5 > len(query) {
		return 0
	}
	return at + 5
}

// welcomeAnswer answers a guest's name query with the welcome page's own
// address, whatever name was asked: so that the guest's first page is the
// welcome page. An address question gets the address, kept for no time;
// any other question gets an empty answer.
func welcomeAnswer(query []byte, address netip.Addr) ([]byte, error) {
	end := questionEnd(query)
	if end == 0 || !address.Is4() {
		return nil, errNotAQuery
	}
	answer := append([]byte{}, query[:end]...)
	flags := dnsFlagAnswer | dnsFlagCanDo | binary.BigEndian.Uint16(query[2:])&dnsFlagRecurse
	binary.BigEndian.PutUint16(answer[2:], flags)
	binary.BigEndian.PutUint16(answer[6:], 0)
	binary.BigEndian.PutUint16(answer[8:], 0)
	binary.BigEndian.PutUint16(answer[10:], 0)
	if binary.BigEndian.Uint16(query[end-4:]) != dnsTypeA || binary.BigEndian.Uint16(query[end-2:]) != dnsClassIN {
		return answer, nil
	}
	binary.BigEndian.PutUint16(answer[6:], 1)
	four := address.As4()
	answer = append(answer, 0xc0, dnsHead, 0, dnsTypeA, 0, dnsClassIN, 0, 0, 0, 0, 0, 4) // the name again, an address, kept 0 s
	return append(answer, four[:]...), nil
}

// upstreamOf reads the network's own name service from resolv.conf's text:
// the first one that is not this computer's welcome address. "" for none.
func upstreamOf(resolvConf string, own netip.Addr) string {
	for _, line := range strings.Split(resolvConf, "\n") {
		fields := strings.Fields(line)
		if len(fields) != 2 || fields[0] != "nameserver" {
			continue
		}
		if a, err := netip.ParseAddr(fields[1]); err == nil && a != own && !a.IsLoopback() {
			return netip.AddrPortFrom(a, 53).String()
		}
	}
	return ""
}

// welcomeWords is the owner's own words for the page, as plain text: what
// is no printable character or line break is left out, and a long text cut.
func welcomeWords(text string) string {
	var b strings.Builder
	for _, r := range strings.TrimSpace(text) {
		if (r >= 0x20 && r != 0x7f || r == '\n') && b.Len() < welcomeMost {
			b.WriteRune(r)
		}
	}
	return b.String()
}
