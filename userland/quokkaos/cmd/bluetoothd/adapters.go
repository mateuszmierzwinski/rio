package main

import (
	"context"
	"errors"
	"os"
	"path/filepath"
	"strings"

	"golang.org/x/sys/unix"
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
