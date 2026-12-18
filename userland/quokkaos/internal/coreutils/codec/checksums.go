package codec

import "strconv"

// posixPolynomial is the CRC-32 generator POSIX cksum divides by, taken
// most significant bit first (hash/crc32 works reflected, so it differs).
const posixPolynomial = 0x04C11DB7

// posixTable is the byte-at-a-time table for posixPolynomial.
var posixTable = makePosixTable()

// makePosixTable builds the MSB-first table for posixPolynomial.
func makePosixTable() [256]uint32 {
	var t [256]uint32
	for i := range t {
		c := uint32(i) << 24
		for range 8 {
			if c&0x80000000 != 0 {
				c = c<<1 ^ posixPolynomial
			} else {
				c <<= 1
			}
		}
		t[i] = c
	}
	return t
}

// posixCRC is POSIX cksum's checksum: the CRC of the data, then of its
// length in as few bytes as hold it (least significant first), inverted.
type posixCRC struct {
	crc uint32
	n   uint64
}

// Write adds p to the CRC.
func (c *posixCRC) Write(p []byte) (int, error) {
	c.crc = crcUpdate(c.crc, p)
	c.n += uint64(len(p))
	return len(p), nil
}

// Sum is the finished checksum.
func (c *posixCRC) Sum() uint32 {
	crc := c.crc
	for n := c.n; n > 0; n >>= 8 {
		crc = crcUpdate(crc, []byte{byte(n)})
	}
	return ^crc
}

// Line is "CRC SIZE", cksum's output before the name.
func (c *posixCRC) Line() string {
	return strconv.FormatUint(uint64(c.Sum()), 10) + " " + strconv.FormatUint(c.n, 10)
}

// crcUpdate is crc carried on over p.
func crcUpdate(crc uint32, p []byte) uint32 {
	for _, b := range p {
		crc = crc<<8 ^ posixTable[byte(crc>>24)^b]
	}
	return crc
}

// bsdSum is sum's default (-r) checksum: a 16-bit rotating sum, its size
// in 1024-byte blocks.
type bsdSum struct {
	sum uint32
	n   uint64
}

// Write adds p to the sum.
func (s *bsdSum) Write(p []byte) (int, error) {
	for _, b := range p {
		s.sum = (s.sum>>1 + (s.sum&1)<<15 + uint32(b)) & 0xffff
	}
	s.n += uint64(len(p))
	return len(p), nil
}

// Line is "SUM BLOCKS" as GNU prints it, the sum zero-padded to five
// digits and the blocks right-aligned in five columns.
func (s *bsdSum) Line() string {
	return zeroPad(strconv.FormatUint(uint64(s.sum), 10), 5) + " " +
		padLeft(strconv.FormatUint(blocksOf(s.n, 1024), 10), 5)
}

// sysvSum is sum -s's checksum: the byte total folded to 16 bits, its size
// in 512-byte blocks.
type sysvSum struct {
	total uint64
	n     uint64
}

// Write adds p to the total.
func (s *sysvSum) Write(p []byte) (int, error) {
	for _, b := range p {
		s.total += uint64(b)
	}
	s.n += uint64(len(p))
	return len(p), nil
}

// Line is "SUM BLOCKS".
func (s *sysvSum) Line() string {
	r := s.total&0xffff + (s.total&0xffffffff)>>16
	sum := r&0xffff + r>>16
	return strconv.FormatUint(sum, 10) + " " + strconv.FormatUint(blocksOf(s.n, 512), 10)
}

// blocksOf is n bytes in blocks of size, rounded up.
func blocksOf(n, size uint64) uint64 {
	return n/size + min(n%size, 1)
}
