package main

import "mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"

// What leads a packet read from the kernel's /dev/wifi, and where a written one goes.
const (
	packetBytes byte = 1 // one transfer from the adapter
	packetCame  byte = 2 // an adapter is there: its product id follows
	packetWent  byte = 3 // the adapter went
	toData      byte = 0
	toMessages  byte = 1
	linkUp      byte = 2 // not a transfer: the adapter carries the kernel's network from now on
	linkDown    byte = 3 // the wired card carries it again
)

// The adapter's product ids.
const (
	productBoot    uint16 = 0x8800 // waiting for its firmware
	productRunning uint16 = 0x8801 // its firmware runs
)

// packet is one packet read from the device.
type packet struct {
	kind    byte
	bytes   []byte // packetBytes: the transfer
	product uint16 // packetCame
}

// band is which radio band a network may be joined on.
type band int

const (
	anyBand band = iota
	only2G4
	only5G
)

// has says whether an access point is on the band.
func (b band) has(n aicfmac.Network) bool {
	return b == anyBand || (b == only5G) == (n.Band == aicfmac.Band5G)
}

// wanted is the network to join.
type wanted struct {
	ssid string
	only band
}

// What the service is doing, as the status file says it in one word.
const (
	stateNoAdapter  = "no-adapter"
	stateOff        = "off"
	stateIdle       = "idle"
	stateJoining    = "joining"
	stateJoined     = "joined"
	stateNoKey      = "no-key"
	stateKeyRefused = "wrong-password" // the access point did not accept the key
	stateNotHeard   = "not-heard"
	stateNotWPA2    = "not-wpa2"
	stateRefused    = "refused"
	stateFault      = "fault"
	stateStopped    = "stopped" // the service has ended
)

// settings are what the service is told to do: whether the radio is used
// at all, which network to keep the system on, on which band, and whether
// the computer's set address stays in force there. revision is a number
// whoever writes the file raises, so that the same wish written again
// (a password typed anew) is seen as a new one.
type settings struct {
	off         bool
	network     string
	keepAddress bool
	only        band
	revision    string
	// The adapter as an access point (plan K11.6): while hotspot is set no
	// network is joined; the adapter offers one of this name instead, on
	// this 2.4 GHz channel (0: the usual one), guarded by the password kept
	// for that name.
	hotspot        bool
	hotspotName    string
	hotspotChannel int
	// hotspotOpen: the hotspot has no password; who joins reaches nothing
	// until they accept the welcome page (plan E4.35, "hotspot_guard=portal").
	hotspotOpen bool
}

// heardNetwork is one network's line in the status: as it was heard
// strongest, and whether its key is kept.
type heardNetwork struct {
	name     string
	signal   int
	channel  int
	security string
	known    bool
}

// status is what the service shows of itself to whoever sets it.
type status struct {
	adapter  bool // a card is there and its firmware runs
	off      bool
	state    string
	network  string // the one joined or being joined
	channel  int
	signal   int
	address  string // the card's own
	firmware string
	heard    []heardNetwork
	stations int // of the hotspot: the ones whose keys are in place
}

// station is the adapter brought up: its messenger and what it said of itself.
type station struct {
	m *messenger
	b aicfmac.Bringup
}
