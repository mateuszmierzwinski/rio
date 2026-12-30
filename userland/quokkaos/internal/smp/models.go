// Package smp is the security manager (Bluetooth Core Specification, Vol 3
// Part H), the initiator's half of low-energy legacy pairing without a
// passkey ("Just Works"): how a keyboard or a mouse with no screen and no
// keys of its own is paired, and how the key it gives is kept so that it
// connects again by itself.
//
// Pure: units in, units and decisions out. The link, the controller's
// encryption and where the keys are kept are the caller's.
//
// Every unit is another device's word; lengths and the order of the
// exchange are checked, and anything out of place ends the pairing.
package smp

// The units' first bytes.
const (
	OpPairingRequest  byte = 0x01
	OpPairingResponse byte = 0x02
	OpConfirm         byte = 0x03
	OpRandom          byte = 0x04
	OpFailed          byte = 0x05
	OpLongTermKey     byte = 0x06 // Encryption Information
	OpKeyIdentity     byte = 0x07 // Central Identification: the key's EDIV and Rand
	OpIdentityKey     byte = 0x08 // Identity Information: the IRK
	OpIdentityAddress byte = 0x09
	OpSigningKey      byte = 0x0a
	OpSecurityRequest byte = 0x0b
)

// Reasons a pairing fails, as Pairing Failed carries them.
const (
	ReasonConfirmFailed  byte = 0x04
	ReasonKeySize        byte = 0x06
	ReasonNotSupported   byte = 0x07
	ReasonUnspecified    byte = 0x08
	ReasonInvalidRequest byte = 0x0a
)

// What this side says of itself in a Pairing Request.
const (
	ioNoInputNoOutput byte = 0x03
	authBonding       byte = 0x01 // keys are kept; no passkey, no secure connections
	keySize           byte = 16
	distEncryption    byte = 0x01 // the long-term key
	distIdentity      byte = 0x02 // the identity key and address
)

// KeyBytes is the length of every key and random number here.
const KeyBytes = 16

// Key is 128 bits, in the order they travel: lowest byte first.
type Key [KeyBytes]byte

// Party is one end of the link as pairing sees it.
type Party struct {
	Address     [6]byte // lowest byte first
	AddressKind byte    // 0 public, 1 random
}

// Bond is what a finished pairing leaves to keep: the key that encrypts
// later connections and how the device names it, and who the device is
// when it shows a changing address.
type Bond struct {
	LongTermKey    Key
	EDIV           uint16
	Rand           [8]byte
	KeySize        byte
	IdentityKey    Key
	Identity       Party
	HasLongTermKey bool
	HasIdentity    bool
}

// Step is what the pairing wants done after a unit was handled.
type Step struct {
	Send         [][]byte // units to send, in order
	Encrypt      bool     // start encrypting the link with ShortTermKey
	ShortTermKey Key
	Done         bool // the pairing is over: Bond holds what to keep
	Bond         Bond
}

// phase is where the exchange stands.
type phase int

const (
	phaseIdle phase = iota
	phaseAwaitResponse
	phaseAwaitConfirm
	phaseAwaitRandom
	phaseAwaitKeys
	phaseOver
)

// Pairing is one pairing in progress, started by this side.
//
// **Only a full 128-bit key is taken.** The specification lets a device
// offer as few as 56 bits; a link encrypted with a short key can be broken
// by trying them all (the weakness behind CVE-2019-9506 on classic links),
// and nothing sold today needs less, so a shorter offer ends the pairing.
//
// **Keys are taken only once the link is encrypted.** One sent in the
// clear, before `Encrypted` was called, ends the pairing: whoever could
// read it could read everything after.
type Pairing struct {
	us, them   Party
	random     Key // this side's random number for the confirm
	request    [7]byte
	response   [7]byte
	theirCheck Key
	expect     byte // the key-distribution bits still to come from the other device
	encrypted  bool // the link runs under the short-term key: keys may come
	phase      phase
	bond       Bond
}
