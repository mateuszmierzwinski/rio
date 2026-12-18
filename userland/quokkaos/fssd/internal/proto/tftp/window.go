package tftp

// window holds the DATA packets sent but not yet acknowledged, one slot per
// block of the window, so a block is sent again byte for byte without
// reading the file again (a netascii stream cannot seek back). Block abs
// (absolute, never wrapped) lives in slot abs mod size.
type window struct {
	slots [][]byte
}

// newWindow allocates size slots for blocks of blockSize bytes, in one
// allocation of size × (4 + blockSize).
func newWindow(size, blockSize int) *window {
	step := dataHeaderSize + blockSize
	all := make([]byte, size*step)
	w := &window{slots: make([][]byte, size)}
	for i := range w.slots {
		w.slots[i] = all[i*step : i*step+step : i*step+step]
	}
	return w
}

// buffer is the full-size slot for block abs, to read a new block into.
func (w *window) buffer(abs uint64) []byte {
	s := w.slots[abs%uint64(len(w.slots))]
	return s[:cap(s)]
}

// keep records the packet built in block abs's slot (its length may be
// shorter than the slot: the last block).
func (w *window) keep(abs uint64, pkt []byte) {
	w.slots[abs%uint64(len(w.slots))] = pkt
}

// packet is the DATA packet kept for block abs.
func (w *window) packet(abs uint64) []byte {
	return w.slots[abs%uint64(len(w.slots))]
}
