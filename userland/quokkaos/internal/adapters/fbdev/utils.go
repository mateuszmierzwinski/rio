package fbdev

import "encoding/binary"

// The fb_var_screeninfo and fb_fix_screeninfo fields read, by byte offset
// (Linux's layout on a 64-bit machine).
const (
	varBytes      = 160
	fixBytes      = 80
	varXres       = 0
	varYres       = 4
	varBpp        = 24
	varRed        = 32
	varGreen      = 44
	varBlue       = 56
	fixSmemLen    = 24
	fixLineLength = 48
)

// parseGeometry reads the two screeninfo structures.
func parseGeometry(v, f []byte) geometry {
	u32 := func(b []byte, at int) int { return int(binary.LittleEndian.Uint32(b[at:])) }
	return geometry{
		width: u32(v, varXres), height: u32(v, varYres), bpp: u32(v, varBpp),
		redAt: u32(v, varRed), greenAt: u32(v, varGreen), blueAt: u32(v, varBlue),
		stride: u32(f, fixLineLength), length: u32(f, fixSmemLen),
	}
}

// checkGeometry accepts XRGB8888 whose lines fit in the mapped length.
func checkGeometry(g geometry) error {
	if g.bpp != 32 || g.redAt != 16 || g.greenAt != 8 || g.blueAt != 0 {
		return ErrFormat
	}
	if g.width <= 0 || g.height <= 0 || g.stride < g.width*4 || g.stride*g.height > g.length {
		return ErrFormat
	}
	return nil
}
