// Package fbdev is the rfb FrameSource over a Linux framebuffer device:
// /dev/fb0, read through a shared, read-only mapping of its pixels.
package fbdev

import (
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

// Framebuffer is a FrameSource that holds a device open until closed.
type Framebuffer interface {
	rfb.FrameSource
	io.Closer
}
