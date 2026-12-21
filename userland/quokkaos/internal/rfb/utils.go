package rfb

import (
	"crypto/des" // #nosec G502 -- VNC authentication is DES (RFC 6143 §7.2.2)
	"crypto/subtle"
	"encoding/binary"
	"math/bits"
)

const (
	pixelFormatBytes = 16
	challengeBytes   = 16
	vncKeyBytes      = 8
)

// parsePixelFormat reads RFB's 16-byte PIXEL_FORMAT.
func parsePixelFormat(b []byte) PixelFormat {
	return PixelFormat{
		BitsPerPixel: b[0], Depth: b[1], BigEndian: b[2] != 0, TrueColour: b[3] != 0,
		RedMax:   binary.BigEndian.Uint16(b[4:]),
		GreenMax: binary.BigEndian.Uint16(b[6:]),
		BlueMax:  binary.BigEndian.Uint16(b[8:]),
		RedShift: b[10], GreenShift: b[11], BlueShift: b[12],
	}
}

// encodePixelFormat writes RFB's 16-byte PIXEL_FORMAT.
func encodePixelFormat(pf PixelFormat) []byte {
	b := make([]byte, pixelFormatBytes)
	b[0], b[1] = pf.BitsPerPixel, pf.Depth
	b[2], b[3] = boolByte(pf.BigEndian), boolByte(pf.TrueColour)
	binary.BigEndian.PutUint16(b[4:], pf.RedMax)
	binary.BigEndian.PutUint16(b[6:], pf.GreenMax)
	binary.BigEndian.PutUint16(b[8:], pf.BlueMax)
	b[10], b[11], b[12] = pf.RedShift, pf.GreenShift, pf.BlueShift
	return b
}

func boolByte(v bool) byte {
	if v {
		return 1
	}
	return 0
}

// validPixelFormat accepts the true-colour formats the server can produce:
// 8, 16 or 32 bits a pixel, each channel's maximum one less than a power
// of two, and every channel inside the pixel. Colour maps are refused —
// a client asking for one gets ErrPixelFormat rather than wrong colours.
func validPixelFormat(pf PixelFormat) error {
	switch pf.BitsPerPixel {
	case 8, 16, 32:
	default:
		return ErrPixelFormat
	}
	if !pf.TrueColour {
		return ErrPixelFormat
	}
	channels := [3][2]int{{int(pf.RedMax), int(pf.RedShift)}, {int(pf.GreenMax), int(pf.GreenShift)},
		{int(pf.BlueMax), int(pf.BlueShift)}}
	for _, c := range channels {
		if !channelFits(c[0], c[1], int(pf.BitsPerPixel)) {
			return ErrPixelFormat
		}
	}
	return nil
}

// channelFits: a maximum of 2^n - 1 (n ≥ 1) whose bits, shifted, stay
// inside a pixel of `bpp` bits.
func channelFits(max, shift, bpp int) bool {
	if max == 0 || max&(max+1) != 0 {
		return false
	}
	return shift+bits.Len(uint(max)) <= bpp
}

// vncKey is the DES key VNC authentication derives from a password: its
// first eight bytes, zero-padded, each with its bits reversed — the
// protocol's long-standing quirk, which every client implements.
func vncKey(password []byte) []byte {
	key := make([]byte, vncKeyBytes)
	for i := 0; i < vncKeyBytes && i < len(password); i++ {
		key[i] = bits.Reverse8(password[i])
	}
	return key
}

// responseMatches says whether `response` is `challenge` DES-encrypted
// under `password`'s key, comparing in constant time.
func responseMatches(challenge, response, password []byte) bool {
	key := vncKey(password)
	defer clear(key)
	// DES because VNC authentication is DES (RFC 6143 §7.2.2) — weak, and
	// the reason for the lockout (lockout.go), the permission-checked
	// password file and the README's advice to keep vncd off untrusted
	// networks. It authenticates; it was never transport security.
	block, err := des.NewCipher(key) // #nosec G405 -- nosemgrep: go.lang.security.audit.crypto.use_of_weak_crypto.use-of-DES
	if err != nil || len(challenge) != challengeBytes || len(response) != challengeBytes {
		return false
	}
	want := make([]byte, challengeBytes)
	defer clear(want)
	block.Encrypt(want[:8], challenge[:8])
	block.Encrypt(want[8:], challenge[8:])
	return subtle.ConstantTimeCompare(want, response) == 1
}

// clampRect cuts `r` to a w×h screen; an empty result has W or H zero.
func clampRect(r Rect, w, h int) Rect {
	x0, y0 := max(r.X, 0), max(r.Y, 0)
	x1, y1 := min(r.X+r.W, w), min(r.Y+r.H, h)
	if x1 <= x0 || y1 <= y0 {
		return Rect{}
	}
	return Rect{X: x0, Y: y0, W: x1 - x0, H: y1 - y0}
}

// changedTiles lists the tiles of `within` whose pixels differ between
// two frames of the same size, `tile` pixels square (cut at the edges).
func changedTiles(prev, cur Frame, within Rect, tile int) []Rect {
	var out []Rect
	for y := within.Y; y < within.Y+within.H; y += tile {
		for x := within.X; x < within.X+within.W; x += tile {
			t := clampRect(Rect{X: x, Y: y, W: tile, H: tile}, within.X+within.W, within.Y+within.H)
			if tileDiffers(prev, cur, t) {
				out = append(out, t)
			}
		}
	}
	return out
}

// tileDiffers compares one rectangle's rows between two frames.
func tileDiffers(prev, cur Frame, t Rect) bool {
	for y := t.Y; y < t.Y+t.H; y++ {
		a, b := y*cur.Stride+t.X*4, y*cur.Stride+(t.X+t.W)*4
		if string(prev.Pix[a:b]) != string(cur.Pix[a:b]) {
			return true
		}
	}
	return false
}

// convertRect renders a rectangle of an XRGB8888 frame in `pf`, row by
// row, as a FramebufferUpdate's raw encoding carries it.
func convertRect(f Frame, r Rect, pf PixelFormat) []byte {
	size := int(pf.BitsPerPixel) / 8
	out := make([]byte, 0, r.W*r.H*size)
	px := make([]byte, size)
	for y := r.Y; y < r.Y+r.H; y++ {
		row := f.Pix[y*f.Stride:]
		for x := r.X; x < r.X+r.W; x++ {
			putPixel(px, convertPixel(binary.LittleEndian.Uint32(row[x*4:]), pf), pf)
			out = append(out, px...)
		}
	}
	return out
}

// convertPixel scales an XRGB8888 pixel's channels to `pf`'s maxima and
// places them at its shifts.
func convertPixel(xrgb uint32, pf PixelFormat) uint32 {
	scale := func(v uint32, max uint16) uint32 { return v * uint32(max) / 255 }
	r, g, b := (xrgb>>16)&0xff, (xrgb>>8)&0xff, xrgb&0xff
	return scale(r, pf.RedMax)<<pf.RedShift | scale(g, pf.GreenMax)<<pf.GreenShift |
		scale(b, pf.BlueMax)<<pf.BlueShift
}

// putPixel writes `v` into `dst` (1, 2 or 4 bytes) in `pf`'s byte order.
func putPixel(dst []byte, v uint32, pf PixelFormat) {
	switch {
	case len(dst) == 1:
		dst[0] = byte(v) // #nosec G115 -- validPixelFormat keeps every channel inside the pixel
	case len(dst) == 2 && pf.BigEndian:
		binary.BigEndian.PutUint16(dst, uint16(v)) // #nosec G115 -- as above
	case len(dst) == 2:
		binary.LittleEndian.PutUint16(dst, uint16(v)) // #nosec G115 -- as above
	case pf.BigEndian:
		binary.BigEndian.PutUint32(dst, v)
	default:
		binary.LittleEndian.PutUint32(dst, v)
	}
}

// maxCaptureSide is the largest screen side Capture takes: past any display
// this board drives, and a bound on what a server can make it allocate.
const maxCaptureSide = 8192

// placeRect copies a rectangle's pixels (four bytes each, w x h) into the
// frame at its place. A rectangle reaching outside the frame, or with too
// few bytes, is refused: a hostile server must not write past the screen.
func placeRect(f *Frame, r Rect, pix []byte) error {
	if r.X < 0 || r.Y < 0 || r.W < 0 || r.H < 0 || r.X+r.W > f.Width || r.Y+r.H > f.Height || len(pix) < r.W*r.H*4 {
		return ErrTooLarge
	}
	for row := 0; row < r.H; row++ {
		at := (r.Y+row)*f.Stride + r.X*4
		copy(f.Pix[at:at+r.W*4], pix[row*r.W*4:(row+1)*r.W*4])
	}
	return nil
}

// inputMessage is an event as RFB carries it: KeyEvent (4, down, padding,
// keysym) or PointerEvent (5, buttons, x, y), coordinates clamped to 16 bits.
func inputMessage(e InputEvent) []byte {
	if e.Key {
		b := []byte{msgKeyEvent, 0, 0, 0, 0, 0, 0, 0}
		if e.Down {
			b[1] = 1
		}
		binary.BigEndian.PutUint32(b[4:], e.Keysym)
		return b
	}
	b := []byte{msgPointerEvent, e.Buttons, 0, 0, 0, 0}
	binary.BigEndian.PutUint16(b[2:], clamp16(e.X))
	binary.BigEndian.PutUint16(b[4:], clamp16(e.Y))
	return b
}

// clamp16 is a coordinate within what RFB's 16 bits carry: below 0 is 0,
// past 65535 is 65535 (a wrap would put the pointer elsewhere).
func clamp16(v int) uint16 {
	switch {
	case v < 0:
		return 0
	case v > 0xffff:
		return 0xffff
	}
	return uint16(v) // #nosec G115 -- within 0..65535 just above
}
