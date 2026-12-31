// Package wpa is the station's side of the WPA2 key handshake with a
// pre-shared key (IEEE 802.11-2020, 12.7: the four messages that agree the
// pairwise key and bring the group key, and the two that renew the group
// key), for CCMP. Written from the standard. Pure: frames in, frames and
// keys out; who carries them is the caller's.
package wpa

// Address is a station's or an access point's address.
type Address [6]byte

// Key is a 128-bit key.
type Key [16]byte

// Nonce is a handshake's random number.
type Nonce [32]byte

// EtherType is the EAPOL frames' type on the network.
const EtherType uint16 = 0x888e

// Key information bits of an EAPOL-Key frame.
const (
	infoVersionMask uint16 = 0x0007
	infoSHA1AES     uint16 = 2 // HMAC-SHA1 for the integrity code, AES key wrap for the data
	infoPairwise    uint16 = 1 << 3
	infoInstall     uint16 = 1 << 6
	infoAck         uint16 = 1 << 7
	infoMIC         uint16 = 1 << 8
	infoSecure      uint16 = 1 << 9
	infoEncrypted   uint16 = 1 << 12
)

const (
	eapolKeyType  = 3  // an EAPOL packet that is a key frame
	descriptorRSN = 2  // the key descriptor of RSN
	eapolHead     = 4  // version, type, length
	keyFixed      = 95 // the key frame's body before its data
	offInfo       = eapolHead + 1
	offReplay     = eapolHead + 5
	offNonce      = eapolHead + 13
	offMIC        = eapolHead + 77
	offDataLen    = eapolHead + 93
	offData       = eapolHead + keyFixed
	micBytes      = 16
	ccmpKeyBytes  = 16
	eapolVersion  = 2
	kdeGTK        = 1 // the group key's entry among the key data
	elementVendor = 0xdd
)

// RSNElement is what a station that wants CCMP with a pre-shared key says
// of itself when it associates, and again in the handshake's second
// message: version 1, CCMP for the group and for the pair, PSK.
var RSNElement = []byte{0x30, 0x14, 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04, 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04,
	0x01, 0x00, 0x00, 0x0f, 0xac, 0x02, 0x00, 0x00}

// Frame is an EAPOL-Key frame's fields.
type Frame struct {
	Info   uint16
	Replay uint64
	Nonce  Nonce
	MIC    [micBytes]byte
	Data   []byte
	raw    []byte // the whole frame, for its integrity code
}

// Keys are what a handshake leaves to install.
type Keys struct {
	Pairwise   *Key // nil when only the group key changed
	Group      Key
	GroupIndex byte
}

// Handshake is the station's side of one association's key handshake.
type Handshake struct {
	pmk         [32]byte
	ap, station Address
	snonce      Nonce
	kck, kek    Key
	tk          Key
	replay      uint64
	seen        bool // a frame's counter has been taken
	havePTK     bool
	done        bool
}
