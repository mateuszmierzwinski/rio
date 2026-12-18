package uploads

import "math/bits"

// ChunkCount is how many chunks an upload of size has.
func ChunkCount(size, chunk int64) int64 {
	if size <= 0 {
		return 0
	}
	return (size + chunk - 1) / chunk
}

// ChunkIndex is the chunk [start, end] of an upload of size is, or -1 when
// the range is not exactly one chunk: it must start on a chunk boundary and
// end where that chunk ends (the upload's last byte for the last chunk).
// This makes overlapping writes impossible and a resend idempotent.
func ChunkIndex(start, end, size, chunk int64) int64 {
	if start < 0 || end < start || end >= size || chunk <= 0 || start%chunk != 0 {
		return -1
	}
	want := min(start+chunk, size) - 1
	if end != want {
		return -1
	}
	return start / chunk
}

// NewBitset is a bitset for n chunks.
func NewBitset(n int64) []uint64 {
	return make([]uint64, (n+63)/64)
}

// SetBit marks chunk i.
func SetBit(b []uint64, i int64) {
	b[i/64] |= 1 << (i & 63)
}

// HasBit reports whether chunk i is marked (false outside the set).
func HasBit(b []uint64, i int64) bool {
	if i < 0 || i/64 >= int64(len(b)) {
		return false
	}
	return b[i/64]&(1<<(i&63)) != 0
}

// CountBits is how many chunks are marked.
func CountBits(b []uint64) int64 {
	n := 0
	for _, w := range b {
		n += bits.OnesCount64(w)
	}
	return int64(n)
}

// ReceivedRanges is the byte ranges the marked chunks cover, merged, and
// the number of bytes in them.
func ReceivedRanges(b []uint64, size, chunk int64) ([]Range, int64) {
	out := []Range{}
	var total int64
	for i := int64(0); i < ChunkCount(size, chunk); i++ {
		if !HasBit(b, i) {
			continue
		}
		start, end := i*chunk, min((i+1)*chunk, size)-1
		total += end - start + 1
		if n := len(out); n > 0 && out[n-1].End+1 == start {
			out[n-1].End = end
			continue
		}
		out = append(out, Range{Start: start, End: end})
	}
	return out, total
}
