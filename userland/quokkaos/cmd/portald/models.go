package main

import "net/netip"

// gateState is how the kernel's gate stands (/proc/net/portal).
type gateState struct {
	on       bool
	address  netip.Addr   // the gated interface's own: where the welcome page is
	admitted []netip.Addr // the computers let through
}

// guests is the network the gated interface gives addresses in: its own address's /24.
func (g gateState) guests() netip.Prefix {
	if !g.on || !g.address.Is4() {
		return netip.Prefix{}
	}
	return netip.PrefixFrom(g.address, 24).Masked()
}

// isGuest says whether a computer is one of the gated interface's.
func (g gateState) isGuest(computer netip.Addr) bool {
	return g.on && computer.Is4() && g.guests().Contains(computer)
}

// isAdmitted says whether a computer has been let through.
func (g gateState) isAdmitted(computer netip.Addr) bool {
	for _, a := range g.admitted {
		if a == computer {
			return true
		}
	}
	return false
}

// page is what the welcome page shows.
type page struct {
	Welcome   string // the owner's own words, when /etc/rio/portal.txt has some
	Connected bool   // the computer is already let through
}
