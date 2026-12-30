package smp

import (
	"crypto/aes"
	"crypto/subtle"
)

// reversed is a copy of b with its bytes in the opposite order: the
// specification writes its numbers highest byte first, the air carries them
// lowest first, and AES is defined on the former.
func reversed(b []byte) []byte {
	out := make([]byte, len(b))
	for i, v := range b {
		out[len(b)-1-i] = v
	}
	return out
}

// encrypt is the security function e: AES-128 of `plain` under `key`, both
// and the result lowest byte first.
func encrypt(key, plain Key) Key {
	var out Key
	block, err := aes.NewCipher(reversed(key[:]))
	if err != nil {
		return out // a 16-byte key is always taken; an all-zero result would only fail the pairing
	}
	high := make([]byte, KeyBytes)
	block.Encrypt(high, reversed(plain[:]))
	copy(out[:], reversed(high))
	return out
}

// xor is a ^ b.
func xor(a, b Key) Key {
	var out Key
	subtle.XORBytes(out[:], a[:], b[:])
	return out
}

// confirm is the confirm value function c1 (Vol 3 Part H, 2.2.3): what each
// side sends before its random number, so that neither can choose its
// number after seeing the other's. `request` and `response` are the two
// pairing units as sent; `initiator` and `responder` the link's two ends.
func confirm(key, random Key, request, response [7]byte, initiator, responder Party) Key {
	var p1, p2 Key
	p1[0], p1[1] = initiator.AddressKind, responder.AddressKind
	copy(p1[2:], request[:])
	copy(p1[9:], response[:])
	copy(p2[0:], responder.Address[:])
	copy(p2[6:], initiator.Address[:])
	return encrypt(key, xor(encrypt(key, xor(random, p1)), p2))
}

// shortTermKey is the key generation function s1 (2.2.4): the key the link
// is first encrypted with, from the low halves of both random numbers, the
// responder's above the initiator's.
func shortTermKey(key, responderRandom, initiatorRandom Key) Key {
	var r Key
	copy(r[0:8], initiatorRandom[0:8])
	copy(r[8:], responderRandom[0:8])
	return encrypt(key, r)
}

// PairingRequest is this side's opening unit: no screen and no keys, keys
// to be kept, and the other device asked for its long-term key and its
// identity; this side hands out none.
func PairingRequest() [7]byte {
	return [7]byte{OpPairingRequest, ioNoInputNoOutput, 0, authBonding, keySize, 0, distEncryption | distIdentity}
}

// SecurityRequested says whether a unit is the other device asking for
// pairing or encryption to begin: a mouse that woke up and wants its link
// secured.
func SecurityRequested(pdu []byte) bool {
	return len(pdu) == 2 && pdu[0] == OpSecurityRequest
}

// failure is the unit that ends a pairing, with its reason.
func failure(reason byte) []byte {
	return []byte{OpFailed, reason}
}
