package main

import "time"

// device is the kernel's /dev/wifi: whole packets read, whole transfers written.
type device interface {
	// Write sends one transfer to the data endpoint or the messages'.
	Write(to byte, transfer []byte) error
	// Read gives the next packet, or errNothingCame after the time.
	Read(within time.Duration) (packet, error)
	Close() error
}

// randomSource gives random bytes.
type randomSource interface {
	Fill(b []byte) error
}

// keyStore keeps networks' keys: what a password and a name make, never the password.
type keyStore interface {
	Save(ssid string, psk [32]byte) error
	Load(ssid string) ([32]byte, error)
}

// desk is where the person's wishes come from and where the service says
// how it stands: for the system's service two small files, for a run from
// the command line the flags and nothing.
type desk interface {
	// Settings gives the settings as they are now.
	Settings() settings
	// Changed says whether they differ from what Settings last gave.
	Changed() bool
	// ScanAsked says, once, that a fresh list of networks was asked for.
	ScanAsked() bool
	// Post shows the status.
	Post(s status)
}
