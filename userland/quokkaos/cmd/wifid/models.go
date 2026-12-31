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
