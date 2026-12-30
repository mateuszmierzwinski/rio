package main

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

// taskFrom is the command line's flags as the one thing to do: listening
// for at most a minute, or a device to connect to, never both.
func taskFrom(listenFor time.Duration, peer string, peerRandom bool) (task, error) {
	t := task{listenFor: listenFor}
	if listenFor < 0 || listenFor > time.Minute {
		return t, errListenRange
	}
	if peer == "" {
		return t, nil
	}
	if listenFor != 0 {
		return t, errOneTask
	}
	address, err := hci.AddressFromText(peer)
	if err != nil {
		return t, err
	}
	t.connect, t.peer = true, address
	if peerRandom {
		t.peerKind = 1
	}
	return t, nil
}
