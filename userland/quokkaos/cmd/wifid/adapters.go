package main

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
	"time"

	"golang.org/x/sys/unix"
)

// receiveRoom holds the longest packet the kernel gives: a kind byte and one transfer.
const receiveRoom = 1 + 16384

// pollEvery bounds one wait in the kernel.
const pollEvery = 100 // milliseconds

// wifiDevice is /dev/wifi.
type wifiDevice struct{ fd int }

// openDevice opens the adapter's device; one holder at a time. Opened so
// that a read with nothing waiting answers at once and the wait is a poll.
func openDevice(path string) (*wifiDevice, error) {
	fd, err := unix.Open(path, unix.O_RDWR|unix.O_CLOEXEC|unix.O_NONBLOCK, 0)
	if err != nil {
		return nil, &os.PathError{Op: "open", Path: path, Err: err}
	}
	return &wifiDevice{fd: fd}, nil
}

func (d *wifiDevice) Write(to byte, transfer []byte) error {
	_, err := unix.Write(d.fd, append([]byte{to}, transfer...))
	return err
}

func (d *wifiDevice) Read(within time.Duration) (packet, error) {
	buf := make([]byte, receiveRoom)
	fds := []unix.PollFd{{Fd: int32(d.fd), Events: unix.POLLIN}} // #nosec G115 -- a file descriptor fits
	for deadline := time.Now().Add(within); ; {
		n, err := unix.Read(d.fd, buf)
		if err == nil {
			if p, ok := parsePacket(buf[:n]); ok {
				return p, nil
			}
			continue
		}
		if !errors.Is(err, unix.EAGAIN) && !errors.Is(err, unix.EINTR) {
			return packet{}, err
		}
		if !time.Now().Before(deadline) {
			return packet{}, errNothingCame
		}
		_, _ = unix.Poll(fds, pollEvery)
	}
}

func (d *wifiDevice) Close() error { return unix.Close(d.fd) }

// dirFirmware reads the maker's files from one directory.
type dirFirmware struct{ dir string }

// ReadFirmware gives the file `name` under the directory; a name that would leave it is refused.
func (f dirFirmware) ReadFirmware(name string) ([]byte, error) {
	if name == "" || !filepath.IsLocal(name) || strings.Contains(name, "\x00") {
		return nil, errOutsideDirectory
	}
	return os.ReadFile(filepath.Join(f.dir, name)) // #nosec G304 -- the name is one of this program's own constants, checked local above
}

// realSleep waits for real.
type realSleep struct{}

func (realSleep) Sleep(d time.Duration) { time.Sleep(d) }
