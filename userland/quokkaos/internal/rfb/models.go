package rfb

import "time"

// Frame is one screen in XRGB8888, little-endian, `Stride` bytes a line.
type Frame struct {
	Width, Height, Stride int
	Pix                   []byte
}

// PixelFormat is RFB's PIXEL_FORMAT (RFC 6143 §7.4).
type PixelFormat struct {
	BitsPerPixel uint8
	Depth        uint8
	BigEndian    bool
	TrueColour   bool
	RedMax       uint16
	GreenMax     uint16
	BlueMax      uint16
	RedShift     uint8
	GreenShift   uint8
	BlueShift    uint8
}

// Rect is a rectangle of the screen, in pixels.
type Rect struct {
	X, Y, W, H int
}

// Limits bound what one client can make the server do.
type Limits struct {
	MaxSessions     int           // connections served at once
	MaxCutText      uint32        // bytes of ClientCutText accepted
	MaxEncodings    uint16        // entries in one SetEncodings
	HandshakeWithin time.Duration // the whole handshake, start to ServerInit
	FrameEvery      time.Duration // how often a waiting update looks for change
	FailuresAllowed int           // failed authentications before a lockout
	LockoutFor      time.Duration // how long an address is then refused
}

// DefaultLimits are the server's unless told otherwise.
var DefaultLimits = Limits{
	MaxSessions:     4,
	MaxCutText:      1 << 20,
	MaxEncodings:    256,
	HandshakeWithin: 10 * time.Second,
	FrameEvery:      100 * time.Millisecond,
	FailuresAllowed: 5,
	LockoutFor:      time.Minute,
}

// nativeFormat is what the server announces: the framebuffer's own
// XRGB8888, so a client that keeps it needs no conversion.
var nativeFormat = PixelFormat{
	BitsPerPixel: 32, Depth: 24, TrueColour: true,
	RedMax: 255, GreenMax: 255, BlueMax: 255,
	RedShift: 16, GreenShift: 8, BlueShift: 0,
}
