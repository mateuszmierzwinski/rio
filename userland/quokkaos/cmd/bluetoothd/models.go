package main

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

// identity is who the controller is once it is ready.
type identity struct {
	Version hci.LocalVersion
	Address hci.Address
	Chip    string // the maker's chip that was patched; empty when none was
}

// heard is what a spell of listening found.
type heard struct {
	Advertisements int // low-energy reports
	Advertisers    int // the different addresses they came from
	Classic        int // classic devices that answered the inquiry
}

// task is the one thing a run was asked to do once the controller is
// ready; nothing set means keep the controller until stopped.
type task struct {
	listenFor time.Duration
	connect   bool
	peer      hci.Address
	peerKind  byte // 0 a public address, 1 a random one
}
