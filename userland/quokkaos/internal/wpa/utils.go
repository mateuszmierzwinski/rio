package wpa

import (
	"bytes"
	"crypto/aes"
	"crypto/hmac"
	"crypto/pbkdf2"
	"crypto/sha1" // #nosec G505 -- WPA2's own: the standard names HMAC-SHA1 for these keys
	"crypto/subtle"
	"encoding/binary"
)

var be = binary.BigEndian

// PSK is the pre-shared key a passphrase and a network's name make
// (PBKDF2 with HMAC-SHA1, 4096 rounds, 256 bits).
func PSK(passphrase, ssid string) ([32]byte, error) {
	var out [32]byte
	if len(passphrase) < 8 || len(passphrase) > 63 {
		return out, ErrPassphrase
	}
	key, err := pbkdf2.Key(sha1.New, passphrase, []byte(ssid), 4096, 32)
	if err != nil {
		return out, err
	}
	copy(out[:], key)
	return out, nil
}

// prf is the standard's pseudo-random function over HMAC-SHA1: n bytes
// from a key, a label and data.
func prf(key []byte, label string, data []byte, n int) []byte {
	var out []byte
	for i := byte(0); len(out) < n; i++ {
		h := hmac.New(sha1.New, key)
		h.Write([]byte(label))
		h.Write([]byte{0})
		h.Write(data)
		h.Write([]byte{i})
		out = h.Sum(out)
	}
	return out[:n]
}

func lowerFirst(a, b []byte) []byte {
	if bytes.Compare(a, b) > 0 {
		a, b = b, a
	}
	return append(append([]byte{}, a...), b...)
}

// PairwiseKeys are the keys of one association: the one that proves
// frames, the one that wraps keys, and the one traffic is ciphered with.
func PairwiseKeys(pmk [32]byte, ap, station Address, anonce, snonce Nonce) (kck, kek, tk Key) {
	data := append(lowerFirst(ap[:], station[:]), lowerFirst(anonce[:], snonce[:])...)
	ptk := prf(pmk[:], "Pairwise key expansion", data, 48)
	copy(kck[:], ptk[0:16])
	copy(kek[:], ptk[16:32])
	copy(tk[:], ptk[32:48])
	return kck, kek, tk
}

// ParseFrame reads an EAPOL-Key frame of an RSN network. What follows the
// length its header says is not the frame's.
func ParseFrame(eapol []byte) (Frame, error) {
	if len(eapol) < offData || eapol[1] != eapolKeyType || eapol[eapolHead] != descriptorRSN {
		return Frame{}, ErrNotAKeyFrame
	}
	whole := eapolHead + int(be.Uint16(eapol[2:]))
	n := int(be.Uint16(eapol[offDataLen:]))
	if whole > len(eapol) || whole < offData+n {
		return Frame{}, ErrNotAKeyFrame
	}
	f := Frame{Info: be.Uint16(eapol[offInfo:]), Replay: be.Uint64(eapol[offReplay:]), Data: eapol[offData : offData+n], raw: eapol[:whole]}
	copy(f.Nonce[:], eapol[offNonce:])
	copy(f.MIC[:], eapol[offMIC:])
	return f, nil
}

// mic is a frame's integrity code under kck: HMAC-SHA1 over the frame with
// the code's own place zero, the first 16 bytes.
func mic(kck Key, frame []byte) [micBytes]byte {
	var out [micBytes]byte
	h := hmac.New(sha1.New, kck[:])
	h.Write(frame[:offMIC])
	h.Write(make([]byte, micBytes))
	h.Write(frame[offMIC+micBytes:])
	copy(out[:], h.Sum(nil))
	return out
}

// micOK says whether the frame's integrity code is the one kck makes.
func micOK(kck Key, f Frame) bool {
	want := mic(kck, f.raw)
	return subtle.ConstantTimeCompare(want[:], f.MIC[:]) == 1
}

// BuildFrame makes the station's key frame: its information bits, the
// counter of the frame it answers, its nonce, its data, and its integrity
// code under kck.
func BuildFrame(info uint16, replay uint64, nonce Nonce, data []byte, kck Key) []byte {
	out := make([]byte, offData+len(data))
	out[0], out[1] = eapolVersion, eapolKeyType
	be.PutUint16(out[2:], uint16(keyFixed+len(data))) // #nosec G115 -- key data is an element and a wrapped key: under 256 bytes
	out[eapolHead] = descriptorRSN
	be.PutUint16(out[offInfo:], info)
	be.PutUint64(out[offReplay:], replay)
	copy(out[offNonce:], nonce[:])
	be.PutUint16(out[offDataLen:], uint16(len(data))) // #nosec G115 -- key data is an element and a wrapped key: under 256 bytes
	copy(out[offData:], data)
	code := mic(kck, out)
	copy(out[offMIC:], code[:])
	return out
}

var wrapIV = [8]byte{0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6}

// Wrap is the AES key wrap (RFC 3394) of whole blocks of key data under
// kek: what an access point does to the group key, and Unwrap undoes.
func Wrap(kek Key, plain []byte) []byte {
	block, err := aes.NewCipher(kek[:])
	if err != nil || len(plain) < 16 || len(plain)%8 != 0 {
		return nil
	}
	n := len(plain) / 8
	a := wrapIV
	r := bytes.Clone(plain)
	var b [16]byte
	for j := 0; j <= 5; j++ {
		for i := 1; i <= n; i++ {
			copy(b[:8], a[:])
			copy(b[8:], r[8*(i-1):8*i])
			block.Encrypt(b[:], b[:])
			be.PutUint64(b[:8], be.Uint64(b[:8])^uint64(n*j+i)) // #nosec G115 -- a small count
			copy(a[:], b[:8])
			copy(r[8*(i-1):], b[8:])
		}
	}
	return append(a[:], r...)
}

// ProvenBy says whether the frame's integrity code is the one kck makes.
func (f Frame) ProvenBy(kck Key) bool { return micOK(kck, f) }

// Unwrap undoes the AES key wrap (RFC 3394) of key data under kek.
func Unwrap(kek Key, wrapped []byte) ([]byte, error) {
	if len(wrapped) < 24 || len(wrapped)%8 != 0 {
		return nil, ErrUnwrap
	}
	block, err := aes.NewCipher(kek[:])
	if err != nil {
		return nil, ErrUnwrap
	}
	n := len(wrapped)/8 - 1
	var a [8]byte
	copy(a[:], wrapped)
	r := bytes.Clone(wrapped[8:])
	var b [16]byte
	for j := 5; j >= 0; j-- {
		for i := n; i >= 1; i-- {
			copy(b[:8], a[:])
			be.PutUint64(b[:8], be.Uint64(b[:8])^uint64(n*j+i)) // #nosec G115 -- the key wrap's counter: blocks times six rounds, a few hundred
			copy(b[8:], r[8*(i-1):8*i])
			block.Decrypt(b[:], b[:])
			copy(a[:], b[:8])
			copy(r[8*(i-1):], b[8:])
		}
	}
	if subtle.ConstantTimeCompare(a[:], wrapIV[:]) != 1 {
		return nil, ErrUnwrap
	}
	return r, nil
}

// GroupKey finds the group key among unwrapped key data: the entry of the
// standard's own kind 1, which holds the key's index and the key.
func GroupKey(data []byte) (Key, byte, error) {
	var key Key
	for len(data) >= 2 && int(data[1]) <= len(data)-2 {
		body := data[2 : 2+int(data[1])]
		if data[0] == elementVendor && len(body) == 6+ccmpKeyBytes && string(body[:3]) == "\x00\x0f\xac" && body[3] == kdeGTK {
			copy(key[:], body[6:])
			return key, body[4] & 3, nil
		}
		if data[0] == elementVendor && len(body) == 0 {
			break // padding: nothing follows it
		}
		data = data[2+len(body):]
	}
	return key, 0, ErrNoGroupKey
}
