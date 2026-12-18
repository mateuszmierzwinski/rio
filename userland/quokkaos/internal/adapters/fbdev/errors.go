package fbdev

import "errors"

// ErrFormat is a framebuffer that is not 32-bit XRGB, the one layout
// served without conversion.
var ErrFormat = errors.New("fbdev: not a 32-bit XRGB framebuffer")
