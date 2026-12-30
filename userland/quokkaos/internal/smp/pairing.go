package smp

import (
	"crypto/subtle"
	"encoding/binary"
)

// Start begins a pairing from this side: `random` is 16 bytes fresh from
// the system's random source, used once. The unit to send first comes back
// with it.
func Start(us, them Party, random Key) (*Pairing, []byte) {
	p := &Pairing{us: us, them: them, random: random, request: PairingRequest(), phase: phaseAwaitResponse}
	return p, p.request[:]
}

// Handle takes one unit the other device sent on the security channel and
// says what to do next. An error ends the pairing; the Step that comes with
// it may still hold a unit to send (the Pairing Failed that tells the other
// side).
func (p *Pairing) Handle(pdu []byte) (Step, error) {
	if len(pdu) == 2 && pdu[0] == OpFailed {
		p.phase = phaseOver
		return Step{}, FailedError{Reason: pdu[1]}
	}
	switch {
	case p.phase == phaseAwaitResponse && len(pdu) == 7 && pdu[0] == OpPairingResponse:
		return p.onResponse(pdu)
	case p.phase == phaseAwaitConfirm && len(pdu) == 1+KeyBytes && pdu[0] == OpConfirm:
		return p.onConfirm(pdu)
	case p.phase == phaseAwaitRandom && len(pdu) == 1+KeyBytes && pdu[0] == OpRandom:
		return p.onRandom(pdu)
	case p.phase == phaseAwaitKeys && p.encrypted:
		return p.onKey(pdu)
	}
	return p.fail(ReasonUnspecified, ErrOutOfOrder)
}

// fail ends the pairing and tells the other device why.
func (p *Pairing) fail(reason byte, err error) (Step, error) {
	p.phase = phaseOver
	return Step{Send: [][]byte{failure(reason)}}, err
}

// onResponse takes the other device's answer to the request, and sends
// this side's confirm value.
func (p *Pairing) onResponse(pdu []byte) (Step, error) {
	if pdu[4] < keySize {
		return p.fail(ReasonKeySize, ErrKeySize)
	}
	copy(p.response[:], pdu)
	p.expect = pdu[6] & (distEncryption | distIdentity)
	p.phase = phaseAwaitConfirm
	check := confirm(Key{}, p.random, p.request, p.response, p.us, p.them)
	return Step{Send: [][]byte{append([]byte{OpConfirm}, check[:]...)}}, nil
}

// onConfirm keeps the other device's confirm value and shows it this side's number.
func (p *Pairing) onConfirm(pdu []byte) (Step, error) {
	copy(p.theirCheck[:], pdu[1:])
	p.phase = phaseAwaitRandom
	return Step{Send: [][]byte{append([]byte{OpRandom}, p.random[:]...)}}, nil
}

// onRandom checks the other device's number against the confirm value it
// sent first, and gives the key the link is to be encrypted with.
func (p *Pairing) onRandom(pdu []byte) (Step, error) {
	var theirs Key
	copy(theirs[:], pdu[1:])
	check := confirm(Key{}, theirs, p.request, p.response, p.us, p.them)
	if subtle.ConstantTimeCompare(check[:], p.theirCheck[:]) != 1 {
		return p.fail(ReasonConfirmFailed, ErrConfirm)
	}
	p.phase = phaseAwaitKeys
	return Step{Encrypt: true, ShortTermKey: shortTermKey(Key{}, theirs, p.random)}, nil
}

// Encrypted is told when the link runs under the short-term key: from here
// the other device's keys are taken. When it promised none, the pairing is
// already over.
func (p *Pairing) Encrypted() Step {
	if p.phase != phaseAwaitKeys {
		return Step{}
	}
	p.encrypted = true
	return p.doneIfComplete()
}

// doneIfComplete ends the pairing once every promised key has come.
func (p *Pairing) doneIfComplete() Step {
	if p.expect != 0 {
		return Step{}
	}
	p.phase = phaseOver
	return Step{Done: true, Bond: p.bond}
}

// onKey takes one unit of the other device's keys.
func (p *Pairing) onKey(pdu []byte) (Step, error) {
	switch {
	case len(pdu) == 1+KeyBytes && pdu[0] == OpLongTermKey && p.expect&distEncryption != 0:
		copy(p.bond.LongTermKey[:], pdu[1:])
		p.bond.KeySize = keySize
	case len(pdu) == 11 && pdu[0] == OpKeyIdentity && p.bond.KeySize != 0 && p.expect&distEncryption != 0:
		p.bond.EDIV = binary.LittleEndian.Uint16(pdu[1:])
		copy(p.bond.Rand[:], pdu[3:])
		p.bond.HasLongTermKey = true
		p.expect &^= distEncryption
	case len(pdu) == 1+KeyBytes && pdu[0] == OpIdentityKey && p.expect&distIdentity != 0:
		copy(p.bond.IdentityKey[:], pdu[1:])
	case len(pdu) == 8 && pdu[0] == OpIdentityAddress && p.expect&distIdentity != 0:
		p.bond.Identity.AddressKind = pdu[1]
		copy(p.bond.Identity.Address[:], pdu[2:])
		p.bond.HasIdentity = true
		p.expect &^= distIdentity
	default:
		return p.fail(ReasonUnspecified, ErrOutOfOrder)
	}
	return p.doneIfComplete(), nil
}
