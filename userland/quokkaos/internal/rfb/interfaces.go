// Package rfb serves a framebuffer over RFB 3.8 (VNC), view only.
//
// The core knows nothing of /dev/fb0 or of where the password lives: a
// FrameSource gives it frames and a Secret gives it the password, each
// time it needs one. cmd/vncd wires the board's adapters in.
package rfb

import (
	"context"
	"net"
)

// FrameSource gives the current screen. Snapshot copies: the frame it
// returns is the caller's and does not change under it.
type FrameSource interface {
	Snapshot() (Frame, error)
}

// Secret reads the VNC password when an authentication needs it, so it
// is never held between connections (Rule 22). The caller zeroes the
// returned bytes after use.
type Secret interface {
	Password() ([]byte, error)
}

// InputSink takes a viewer's pointer and keys (plan E4.4), after it has
// logged in. A server without one is view-only, which is the default.
type InputSink interface {
	Pointer(x, y int, buttons uint8)
	Key(keysym uint32, down bool)
}

// Server serves RFB clients on a listener until its context ends.
type Server interface {
	Serve(ctx context.Context, l net.Listener) error
}

// messageHandler handles one client message type, its type byte already
// read. The session's dispatch map holds one per type (handlers.go).
type messageHandler interface {
	handle(ctx context.Context, s *session) error
}
