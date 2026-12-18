package shellos

import (
	"os"

	"golang.org/x/sys/unix"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// Terminal is the shell's terminal through termios ioctls on one
// descriptor. saved is the mode it had when the shell took it.
type Terminal struct {
	fd    int
	saved unix.Termios
}

// NewTerminal takes the terminal on f, or fails when f is not one.
func NewTerminal(f *os.File) (port.Terminal, error) {
	fd := int(f.Fd()) // #nosec G115 -- a descriptor
	saved, err := unix.IoctlGetTermios(fd, unix.TCGETS)
	if err != nil {
		return nil, err
	}
	return &Terminal{fd: fd, saved: *saved}, nil
}

// Raw turns off line editing, echo and the signal keys.
func (t *Terminal) Raw() error {
	raw := t.saved
	raw.Lflag &^= unix.ICANON | unix.ECHO | unix.ISIG
	raw.Cc[unix.VMIN], raw.Cc[unix.VTIME] = 1, 0
	return t.set(&raw)
}

// Cooked is the starting mode with VSUSP disabled.
func (t *Terminal) Cooked() error {
	cooked := t.saved
	cooked.Cc[unix.VSUSP] = 0
	return t.set(&cooked)
}

// Restore puts back the starting mode.
func (t *Terminal) Restore() error {
	saved := t.saved
	return t.set(&saved)
}

// Columns is TIOCGWINSZ's width, 80 when it is unknown.
func (t *Terminal) Columns() int {
	ws, err := unix.IoctlGetWinsize(t.fd, unix.TIOCGWINSZ)
	if err != nil || ws.Col == 0 {
		return 80
	}
	return int(ws.Col)
}

func (t *Terminal) set(mode *unix.Termios) error {
	return unix.IoctlSetTermios(t.fd, unix.TCSETS, mode)
}
