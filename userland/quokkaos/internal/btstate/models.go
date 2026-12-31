// Package btstate is what the Bluetooth service knows and says: the devices
// it has heard, the lines it writes for the desktop to read, and the
// commands the desktop writes back. Pure.
//
// The devices are whatever is in the air, so the table is bounded and every
// name in it was made safe to show before it got here (hci.ParseHeard).
package btstate

import (
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

// MostDevices bounds the table: a street full of beacons, or someone
// sending advertisements from made-up addresses, does not grow it.
const MostDevices = 128

// MostListed is how many devices a status carries: what a menu can show.
const MostListed = 16

// Device is one device heard.
type Device struct {
	Address     hci.Address
	AddressKind byte // 0 public, 1 random
	Name        string
	Appearance  uint16
	RSSI        int8
	Seen        time.Time
	Connected   bool
	Paired      bool // its keys are kept: it need not be paired again
}

// Table is the devices heard, by address.
type Table struct {
	devices map[hci.Address]*Device
}

// Status is everything the desktop is told.
type Status struct {
	Present   bool // there is a controller
	Enabled   bool // its radio is in use
	Searching bool // a search a person asked for is going on
	Address   hci.Address
	Devices   []Device
	Note      string // the last thing that happened, for a person: "" when nothing
}

// The commands the desktop may give.
const (
	VerbEnable  = "enable"
	VerbDisable = "disable"
	VerbConnect = "connect"
	VerbSearch  = "search" // look for devices afresh: the list begins again
)

// Command is one line the desktop wrote.
type Command struct {
	Verb    string
	Address hci.Address // for VerbConnect
}
