package uploads

import "testing"

func TestChunkMath(t *testing.T) {
	if ChunkCount(0, 4) != 0 || ChunkCount(4, 4) != 1 || ChunkCount(5, 4) != 2 {
		t.Fatal("ChunkCount")
	}
	if ChunkIndex(4, 7, 10, 4) != 1 || ChunkIndex(8, 9, 10, 4) != 2 || ChunkIndex(8, 11, 10, 4) != -1 ||
		ChunkIndex(2, 5, 10, 4) != -1 || ChunkIndex(0, 3, 10, 0) != -1 {
		t.Fatal("ChunkIndex")
	}
}

func TestBitsAndRanges(t *testing.T) {
	b := NewBitset(70)
	SetBit(b, 0)
	SetBit(b, 1)
	SetBit(b, 69)
	if !HasBit(b, 69) || HasBit(b, 2) || HasBit(b, 500) || HasBit(b, -1) || CountBits(b) != 3 {
		t.Fatal("bits")
	}
	r, n := ReceivedRanges(b, 278, 4)
	if len(r) != 2 || r[0] != (Range{0, 7}) || r[1] != (Range{276, 277}) || n != 10 {
		t.Fatalf("%+v %d", r, n)
	}
}

func BenchmarkChunkCount(b *testing.B) {
	for b.Loop() {
		_ = ChunkCount(1<<30, 8<<20)
	}
}

func BenchmarkChunkIndex(b *testing.B) {
	for b.Loop() {
		_ = ChunkIndex(8<<20, 16<<20-1, 1<<30, 8<<20)
	}
}

func BenchmarkNewBitset(b *testing.B) {
	for b.Loop() {
		_ = NewBitset(128)
	}
}

func BenchmarkSetBit(b *testing.B) {
	bs := NewBitset(128)
	for b.Loop() {
		SetBit(bs, 77)
	}
}

func BenchmarkHasBit(b *testing.B) {
	bs := NewBitset(128)
	for b.Loop() {
		_ = HasBit(bs, 77)
	}
}

func BenchmarkCountBits(b *testing.B) {
	bs := NewBitset(128)
	for b.Loop() {
		_ = CountBits(bs)
	}
}

func BenchmarkReceivedRanges(b *testing.B) {
	bs := NewBitset(128)
	for i := int64(0); i < 128; i += 3 {
		SetBit(bs, i)
	}
	for b.Loop() {
		_, _ = ReceivedRanges(bs, 128*(8<<20), 8<<20)
	}
}
