package rawterm

import (
	"os"
	"sync"

	"golang.org/x/sys/unix"
)

// The screen switches: the alternate screen keeps the shell's scrollback as
// it was when the program exits.
const (
	enterAltScreen = "\x1b[?1049h\x1b[H\x1b[2J"
	leaveAltScreen = "\x1b[2J\x1b[?1049l"
)

// rawTerminal reads keys raw from in and draws on out.
type rawTerminal struct {
	in, out *os.File
	saved   unix.Termios
	alt     bool
	once    sync.Once
}

// Open puts in into raw mode (no ICANON, ECHO, ISIG or ICRNL, so every
// control key, ^C included, reaches the program) and, when asked, switches
// out to the alternate screen. in is usually standard input, or /dev/tty
// when standard input is a pipe being read.
func Open(in, out *os.File, o Options) (Terminal, error) {
	fd := int(in.Fd()) // #nosec G115 -- a descriptor
	saved, err := unix.IoctlGetTermios(fd, unix.TCGETS)
	if err != nil {
		return nil, err
	}
	raw := *saved
	raw.Lflag &^= unix.ICANON | unix.ECHO | unix.ISIG
	raw.Iflag &^= unix.ICRNL
	raw.Cc[unix.VMIN], raw.Cc[unix.VTIME] = 1, 0
	if err := unix.IoctlSetTermios(fd, unix.TCSETS, &raw); err != nil {
		return nil, err
	}
	if o.AltScreen {
		_, _ = out.WriteString(enterAltScreen)
	}
	return &rawTerminal{in: in, out: out, saved: *saved, alt: o.AltScreen}, nil
}

func (t *rawTerminal) Read(p []byte) (int, error)  { return t.in.Read(p) }
func (t *rawTerminal) Write(p []byte) (int, error) { return t.out.Write(p) }

// Size is the window, 24x80 when it cannot be read or is implausibly small.
func (t *rawTerminal) Size() (int, int) {
	ws, err := unix.IoctlGetWinsize(int(t.out.Fd()), unix.TIOCGWINSZ) // #nosec G115 -- a descriptor
	if err != nil || ws.Row < 5 || ws.Col == 0 {
		return 24, 80
	}
	return int(ws.Row), int(ws.Col)
}

// Restore leaves the alternate screen and puts the saved mode back, once.
func (t *rawTerminal) Restore() {
	t.once.Do(func() {
		if t.alt {
			_, _ = t.out.WriteString(leaveAltScreen)
		}
		saved := t.saved
		_ = unix.IoctlSetTermios(int(t.in.Fd()), unix.TCSETS, &saved) // #nosec G115 -- a descriptor
	})
}

// IsTerminal is whether f is a terminal: the test that decides between
// paging and copying the text straight through.
func IsTerminal(f *os.File) bool {
	_, err := unix.IoctlGetTermios(int(f.Fd()), unix.TCGETS) // #nosec G115 -- a descriptor
	return err == nil
}
