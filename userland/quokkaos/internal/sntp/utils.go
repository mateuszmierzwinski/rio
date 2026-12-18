package sntp

import (
	"encoding/binary"
	"time"
)

// ntpEpochOffset is the seconds from 1900 (NTP's era 0) to 1970 (Unix).
const ntpEpochOffset = 2208988800

// Fields of the packet (RFC 4330 §4).
const (
	offMode        = 0
	offStratum     = 1
	offOriginate   = 24
	offReceive     = 32
	offTransmit    = 40
	modeClient     = 3
	modeServer     = 4
	versionFour    = 4
	leapUnsynced   = 3
	stratumUnsync  = 16
	plausibleFloor = 1577836800 // 2020-01-01: older is a parse gone wrong, never the time
)

// Request is a client packet stamped with `sent` as its transmit time —
// which the server echoes as the originate time, so a reply can be matched
// to this request (and a spoofed one that does not echo it is refused).
func Request(sent time.Time) []byte {
	p := make([]byte, PacketSize)
	p[offMode] = versionFour<<3 | modeClient
	putTimestamp(p[offTransmit:], sent)
	return p
}

// Parse reads a server's reply to the request sent at `sent`, received at
// `received` (both by the client's clock, whatever it says).
func Parse(reply []byte, sent, received time.Time) (Answer, error) {
	if len(reply) < PacketSize {
		return Answer{}, ErrShort
	}
	if err := checkHeader(reply); err != nil {
		return Answer{}, err
	}
	if !timestampEqual(reply[offOriginate:], sent) {
		return Answer{}, ErrNotOurs
	}
	t2, t3 := timestampAt(reply[offReceive:]), timestampAt(reply[offTransmit:])
	if t3.Unix() < plausibleFloor {
		return Answer{}, ErrImplausible
	}
	rtt := received.Sub(sent) - t3.Sub(t2)
	if rtt < 0 {
		rtt = 0
	}
	return Answer{Now: t3.Add(rtt / 2), RoundTrip: rtt, Stratum: reply[offStratum]}, nil
}

// checkHeader refuses a reply that is not a synchronised server's answer.
func checkHeader(reply []byte) error {
	switch {
	case reply[offMode]&7 != modeServer:
		return ErrNotServer
	case reply[offStratum] == 0:
		return ErrKissOfDeath
	case reply[offMode]>>6 == leapUnsynced || reply[offStratum] >= stratumUnsync:
		return ErrUnsynced
	}
	return nil
}

// putTimestamp writes t as NTP's 32.32 fixed point.
func putTimestamp(b []byte, t time.Time) {
	secs := uint64(t.Unix()) + ntpEpochOffset                  // #nosec G115 -- a time after 1970
	frac := uint64(t.Nanosecond()) << 32 / uint64(time.Second) // #nosec G115 -- 0..999999999
	binary.BigEndian.PutUint32(b, uint32(secs))                // #nosec G115 -- NTP era 0 wraps by design
	binary.BigEndian.PutUint32(b[4:], uint32(frac))            // #nosec G115 -- < 2^32
}

// timestampAt reads NTP's 32.32 fixed point as a time (era 0).
func timestampAt(b []byte) time.Time {
	secs := int64(binary.BigEndian.Uint32(b)) - ntpEpochOffset
	frac := int64(binary.BigEndian.Uint32(b[4:]))
	return time.Unix(secs, frac*int64(time.Second)>>32)
}

// timestampEqual reports whether b holds exactly the timestamp of t.
func timestampEqual(b []byte, t time.Time) bool {
	want := make([]byte, 8)
	putTimestamp(want, t)
	return string(b[:8]) == string(want)
}
