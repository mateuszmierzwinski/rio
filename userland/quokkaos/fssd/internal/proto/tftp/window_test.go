package tftp

import "testing"

func TestWindowSlots(t *testing.T) {
	w := newWindow(4, 8)
	for abs := uint64(1); abs <= 6; abs++ {
		buf := w.buffer(abs)
		if len(buf) != 12 {
			t.Fatalf("slot %d is %d bytes", abs, len(buf))
		}
		buf[4] = byte(abs)
		w.keep(abs, buf[:5])
	}
	if p := w.packet(6); len(p) != 5 || p[4] != 6 {
		t.Fatalf("block 6: %v", p)
	}
	if len(w.buffer(5)) != 12 {
		t.Fatal("a short kept packet shrank its slot")
	}
	w.buffer(3)[4] = 99
	if w.packet(5)[4] != 5 || w.packet(4)[4] != 4 || w.packet(7)[4] != 99 {
		t.Fatal("slots overlap")
	}
}

func BenchmarkWindowBuffer(b *testing.B) {
	w := newWindow(64, 1468)
	var abs uint64
	for b.Loop() {
		abs++
		w.keep(abs, w.buffer(abs)[:100])
	}
}
