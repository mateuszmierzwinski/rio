package sshd

import "math"

// sizeOf is a client's window size as a terminal takes it: clamped to what
// the kernel's 16-bit fields hold, and 24x80 for a dimension given as 0
// (a program laid out for zero columns draws nothing).
func sizeOf(rows, cols uint32) WindowSize {
	return WindowSize{Rows: cell(rows, 24), Cols: cell(cols, 80)}
}

// cell is one dimension, def when it is 0.
func cell(v uint32, def uint16) uint16 {
	if v == 0 {
		return def
	}
	return uint16(min(v, math.MaxUint16)) // #nosec G115 -- clamped to the type's range
}
