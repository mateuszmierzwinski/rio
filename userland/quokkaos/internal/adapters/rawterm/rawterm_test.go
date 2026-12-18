package rawterm

import (
	"os"
	"strconv"
	"strings"
	"testing"
	"time"

	"golang.org/x/sys/unix"
)

// A file that is not a terminal is refused rather than drawn on blind.
func TestOpenRefusesWhatIsNotATerminal(t *testing.T) {
	f, err := os.CreateTemp(t.TempDir(), "notatty")
	if err != nil {
		t.Fatal(err)
	}
	defer func() { _ = f.Close() }()
	if IsTerminal(f) {
		t.Fatal("a regular file is a terminal")
	}
	if term, err := Open(f, f, Options{AltScreen: true}); err == nil || term != nil {
		t.Fatalf("a regular file opened as a terminal: %v", term)
	}
}

// openPair is a pseudo-terminal pair from /dev/ptmx, or a skip where the
// test runs without one.
func openPair(t *testing.T) (master, slave *os.File) {
	t.Helper()
	master, err := os.OpenFile("/dev/ptmx", os.O_RDWR, 0)
	if err != nil {
		t.Skipf("no /dev/ptmx: %v", err)
	}
	t.Cleanup(func() { _ = master.Close() })
	fd := int(master.Fd()) // #nosec G115 -- a descriptor
	if err := unix.IoctlSetPointerInt(fd, unix.TIOCSPTLCK, 0); err != nil {
		t.Skipf("unlockpt: %v", err)
	}
	n, err := unix.IoctlGetInt(fd, unix.TIOCGPTN)
	if err != nil {
		t.Skipf("ptsname: %v", err)
	}
	slave, err = os.OpenFile("/dev/pts/"+strconv.Itoa(n), os.O_RDWR, 0)
	if err != nil {
		t.Skipf("open slave: %v", err)
	}
	t.Cleanup(func() { _ = slave.Close() })
	return master, slave
}

func TestOpenMakesTheTerminalRawAndRestoreUndoesIt(t *testing.T) {
	master, slave := openPair(t)
	if !IsTerminal(slave) {
		t.Fatal("a pty is not a terminal")
	}
	term, err := Open(slave, slave, Options{AltScreen: true})
	if err != nil {
		t.Fatal(err)
	}
	mode, _ := unix.IoctlGetTermios(int(slave.Fd()), unix.TCGETS) // #nosec G115 -- a descriptor
	if mode.Lflag&(unix.ICANON|unix.ECHO|unix.ISIG) != 0 {
		t.Fatalf("not raw: lflag %#x", mode.Lflag)
	}
	if rows, cols := term.Size(); rows != 24 || cols != 80 {
		t.Errorf("a window of 0x0 should read as 24x80, got %dx%d", rows, cols)
	}
	term.Restore()
	term.Restore()
	mode, _ = unix.IoctlGetTermios(int(slave.Fd()), unix.TCGETS) // #nosec G115 -- a descriptor
	if mode.Lflag&unix.ICANON == 0 {
		t.Fatalf("not restored: lflag %#x", mode.Lflag)
	}
	buf := make([]byte, 256)
	_ = master.SetReadDeadline(time.Now().Add(2 * time.Second))
	n, _ := master.Read(buf)
	if got := string(buf[:n]); !strings.HasPrefix(got, enterAltScreen) {
		t.Errorf("the alternate screen was not entered: %q", got)
	}
}
