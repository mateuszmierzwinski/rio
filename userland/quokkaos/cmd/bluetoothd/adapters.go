package main

import (
	"context"
	"crypto/rand"
	"errors"
	"io"
	"os"
	"path/filepath"
	"strings"

	"golang.org/x/sys/unix"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/btbond"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/btstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/smp"
)

// receiveRoom holds the longest packet the kernel gives: a kind byte, a
// data packet's header and the most its length can say on a controller.
const receiveRoom = 1 + 4 + 1021

// pollEvery bounds how long a wait goes without looking at its context.
const pollEvery = 200 // milliseconds

// deviceTransport is /dev/bluetooth: the kernel's USB transport, a whole
// packet a read and a write.
type deviceTransport struct{ fd int }

// openDevice opens the controller's device; one holder at a time. It is
// opened so that a read with nothing waiting answers at once: a read that
// waited in the kernel would outlast every deadline here whenever the
// controller has nothing to say (two runs hung that way, 2026-12-30).
func openDevice(path string) (*deviceTransport, error) {
	fd, err := unix.Open(path, unix.O_RDWR|unix.O_CLOEXEC|unix.O_NONBLOCK, 0)
	if err != nil {
		return nil, &os.PathError{Op: "open", Path: path, Err: err}
	}
	return &deviceTransport{fd: fd}, nil
}

func (d *deviceTransport) Send(packet []byte) error {
	_, err := unix.Write(d.fd, packet)
	return err
}

// Receive reads the next packet. The device answers "nothing yet" at once,
// so the wait is a poll, woken by the kernel when a packet comes.
func (d *deviceTransport) Receive(ctx context.Context) ([]byte, error) {
	buf := make([]byte, receiveRoom)
	fds := []unix.PollFd{{Fd: int32(d.fd), Events: unix.POLLIN}} // #nosec G115 -- a file descriptor fits
	for {
		if err := ctx.Err(); err != nil {
			return nil, err // looked at before every read: a controller that never stops talking must not outlast it
		}
		n, err := unix.Read(d.fd, buf)
		if err == nil {
			return buf[:n], nil
		}
		if !errors.Is(err, unix.EAGAIN) && !errors.Is(err, unix.EINTR) {
			return nil, err
		}
		_, _ = unix.Poll(fds, pollEvery)
	}
}

func (d *deviceTransport) Close() error { return unix.Close(d.fd) }

// dirFirmware reads makers' files from one directory (the board's /lib/firmware).
type dirFirmware struct{ dir string }

// Read gives the file `name` under the directory; a name that would leave
// it is refused.
func (f dirFirmware) Read(name string) ([]byte, error) {
	if name == "" || !filepath.IsLocal(name) || strings.Contains(name, "\x00") {
		return nil, errOutsideDirectory
	}
	return os.ReadFile(filepath.Join(f.dir, name)) // #nosec G304 -- the name is one of this program's own constants, checked local above
}

// fileStatus is the status as a file: written beside itself and moved into
// place, so a reader never sees half of one.
type fileStatus struct{ path string }

func (f fileStatus) Write(text string) error {
	part := f.path + ".part"
	if err := os.WriteFile(part, []byte(text), 0o644); err != nil { // #nosec G306 -- the desktop's panel reads it; it holds nothing secret
		return err
	}
	return os.Rename(part, f.path)
}

// commandFileMost bounds one command file: the longest is "connect" and an address.
const commandFileMost = 64

// spoolCommands is the desktop's commands as files in a directory: one
// command a file, written under a name that starts with a dot and renamed,
// so a file seen here is whole. (minikern has no named pipes; a directory
// needs nothing of the kernel.) The oldest name is taken first.
type spoolCommands struct{ dir string }

// newSpool makes the directory, empty: commands left from a service that is gone are not this one's.
func newSpool(dir string) (spoolCommands, error) {
	if err := os.RemoveAll(dir); err != nil {
		return spoolCommands{}, err
	}
	return spoolCommands{dir: dir}, os.MkdirAll(dir, 0o700)
}

// Next takes the next command, if one waits. A file that is no command
// (too long, not a regular file's worth of text, nonsense) is removed and
// passed over.
func (s spoolCommands) Next() (btstate.Command, bool) {
	entries, err := os.ReadDir(s.dir)
	if err != nil {
		return btstate.Command{}, false
	}
	for _, e := range entries {
		if strings.HasPrefix(e.Name(), ".") || !e.Type().IsRegular() {
			continue
		}
		path := filepath.Join(s.dir, e.Name())
		text, err := readSmall(path, commandFileMost)
		_ = os.Remove(path)
		if cmd, bad := btstate.ParseCommand(text); err == nil && bad == nil {
			return cmd, true
		}
	}
	return btstate.Command{}, false
}

// readSmall reads a file of at most `most` bytes; a longer one is an error.
func readSmall(path string, most int64) (string, error) {
	f, err := os.Open(path) // #nosec G304 -- a name this program just listed in its own directory
	if err != nil {
		return "", err
	}
	defer func() { _ = f.Close() }()
	buf := make([]byte, most+1)
	n, err := io.ReadFull(f, buf)
	if err == nil {
		return "", errCommandTooLong
	}
	if !errors.Is(err, io.EOF) && !errors.Is(err, io.ErrUnexpectedEOF) {
		return "", err
	}
	return string(buf[:n]), nil
}

// dirBonds keeps each paired device's keys in a file of its own, named by
// the device's address, in a directory only root can read.
type dirBonds struct{ dir string }

// path is the file for one device: its address with dashes for colons.
func (b dirBonds) path(address hci.Address) string {
	return filepath.Join(b.dir, strings.ReplaceAll(address.Text(), ":", "-")+".bond")
}

// Save writes the keys beside their final name and renames, 0600.
func (b dirBonds) Save(address hci.Address, bond smp.Bond) error {
	if err := os.MkdirAll(b.dir, 0o700); err != nil {
		return err
	}
	part := b.path(address) + ".part"
	if err := os.WriteFile(part, []byte(btbond.Encode(bond)), 0o600); err != nil {
		return err
	}
	return os.Rename(part, b.path(address))
}

// Load reads a device's kept keys; false when there are none or the file is not whole.
func (b dirBonds) Load(address hci.Address) (smp.Bond, bool) {
	text, err := readSmall(b.path(address), btbond.MaxFile)
	if err != nil {
		return smp.Bond{}, false
	}
	bond, err := btbond.Decode(text)
	return bond, err == nil
}

// Has says whether keys are kept for the device and read back whole.
func (b dirBonds) Has(address hci.Address) bool {
	_, ok := b.Load(address)
	return ok
}

// systemRandom is the system's random source.
type systemRandom struct{}

func (systemRandom) Key() (smp.Key, error) {
	var k smp.Key
	_, err := rand.Read(k[:])
	return k, err
}
