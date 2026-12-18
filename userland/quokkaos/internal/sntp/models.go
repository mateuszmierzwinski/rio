// Package sntp is the client half of the Simple Network Time Protocol
// (RFC 4330): the request a client sends, and what the server's reply says
// the time is. Pure — no sockets, no clocks; cmd/timesyncd owns those.
package sntp

import "time"

// PacketSize is an SNTP packet without extensions or authentication.
const PacketSize = 48

// Answer is what one exchange learned.
type Answer struct {
	// Now is the server's time at the moment the reply arrived, corrected
	// for half the round trip.
	Now time.Time
	// RoundTrip is how long the exchange took, less the server's own delay.
	RoundTrip time.Duration
	// Stratum is the server's distance from a reference clock (1 = has one).
	Stratum uint8
}
