package main

import "net/netip"

// gate is the kernel's gate on the shared interface (plan E4.35).
type gate interface {
	// State says whether the gate is on, where, and who is through.
	State() gateState
	// Admit lets a computer through.
	Admit(computer netip.Addr) error
}

// resolver asks the network's own name service.
type resolver interface {
	// Resolve sends a query as it is and gives the answer as it is.
	Resolve(query []byte) ([]byte, error)
}
