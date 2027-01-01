package adb

import (
	"crypto/rsa"
	"encoding/base64"
	"encoding/binary"
	"math"
	"math/big"
)

// checksum is the sum of a payload's bytes.
func checksum(data []byte) uint32 {
	var sum uint32
	for _, b := range data {
		sum += uint32(b)
	}
	return sum
}

// encodeHeader builds a message's header.
func encodeHeader(m message) []byte {
	b := make([]byte, headerBytes)
	binary.LittleEndian.PutUint32(b[0:], m.Command)
	binary.LittleEndian.PutUint32(b[4:], m.Arg0)
	binary.LittleEndian.PutUint32(b[8:], m.Arg1)
	binary.LittleEndian.PutUint32(b[12:], uint32(len(m.Data))) // #nosec G115 -- what this side sends is at most maxData
	binary.LittleEndian.PutUint32(b[16:], checksum(m.Data))
	binary.LittleEndian.PutUint32(b[20:], m.Command^0xffffffff)
	return b
}

// decodeHeader reads a header: the message without its payload, and the
// payload's length.
func decodeHeader(b []byte) (message, uint32, error) {
	if len(b) != headerBytes {
		return message{}, 0, ErrMessage
	}
	m := message{Command: binary.LittleEndian.Uint32(b[0:]), Arg0: binary.LittleEndian.Uint32(b[4:]), Arg1: binary.LittleEndian.Uint32(b[8:])}
	length := binary.LittleEndian.Uint32(b[12:])
	if binary.LittleEndian.Uint32(b[20:]) != m.Command^0xffffffff {
		return message{}, 0, ErrMessage
	}
	if length > maxData {
		return message{}, 0, ErrTooLong
	}
	return m, length, nil
}

// littleEndian writes v as `n` bytes, lowest first.
func littleEndian(v *big.Int, n int) []byte {
	be := v.Bytes()
	out := make([]byte, n)
	for i := 0; i < len(be) && i < n; i++ {
		out[i] = be[len(be)-1-i]
	}
	return out
}

// EncodePublicKey writes a 2048-bit key as Android stores it: the count of
// words, -1/n mod 2^32, n, R^2 mod n (R = 2^2048) and the exponent, in
// base64, then the key's name.
func EncodePublicKey(key *rsa.PublicKey, name string) ([]byte, error) {
	if key.N.BitLen() != KeyBits || key.E <= 0 || key.E > math.MaxInt32 {
		return nil, ErrKey
	}
	word := new(big.Int).Lsh(big.NewInt(1), 32)
	n0 := new(big.Int).Mod(key.N, word)
	n0inv := new(big.Int).ModInverse(n0, word)
	if n0inv == nil {
		return nil, ErrKey
	}
	n0inv.Sub(word, n0inv)
	rr := new(big.Int).Lsh(big.NewInt(1), 2*KeyBits)
	rr.Mod(rr, key.N)
	raw := binary.LittleEndian.AppendUint32(nil, keyWords)
	raw = binary.LittleEndian.AppendUint32(raw, uint32(n0inv.Uint64())) // #nosec G115 -- under 2^32: it was reduced by that above
	raw = append(raw, littleEndian(key.N, KeyBits/8)...)
	raw = append(raw, littleEndian(rr, KeyBits/8)...)
	raw = binary.LittleEndian.AppendUint32(raw, uint32(key.E)) // #nosec G115 -- positive and inside 32 bits, checked at the top
	out := []byte(base64.StdEncoding.EncodeToString(raw))
	return append(append(append(out, ' '), name...), 0), nil
}

// printable makes what a device says of itself safe to print.
func printable(b []byte) string {
	out := make([]byte, 0, len(b))
	for _, c := range b {
		if c == 0 {
			break
		}
		if c < 0x20 || c > 0x7e {
			c = '?'
		}
		out = append(out, c)
	}
	return string(out)
}
