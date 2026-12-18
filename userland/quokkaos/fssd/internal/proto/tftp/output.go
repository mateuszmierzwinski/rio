package tftp

import "encoding/binary"

// encodeError is an ERROR packet carrying pe's code and fixed message.
func encodeError(pe *protoError) []byte {
	pkt := make([]byte, 4, 5+len(pe.msg))
	binary.BigEndian.PutUint16(pkt, opERROR)
	binary.BigEndian.PutUint16(pkt[2:], pe.code)
	pkt = append(pkt, pe.msg...)
	return append(pkt, 0)
}

// encodeOACK is an OACK packet naming each accepted option and its value.
func encodeOACK(opts []option) []byte {
	pkt := make([]byte, 2, 64)
	binary.BigEndian.PutUint16(pkt, opOACK)
	for _, o := range opts {
		pkt = append(pkt, o.name...)
		pkt = append(pkt, 0)
		pkt = append(pkt, o.value...)
		pkt = append(pkt, 0)
	}
	return pkt
}

// putDataHeader writes a DATA header for block into the first 4 bytes of pkt.
func putDataHeader(pkt []byte, block uint16) {
	binary.BigEndian.PutUint16(pkt, opDATA)
	binary.BigEndian.PutUint16(pkt[2:], block)
}
