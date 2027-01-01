package main

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"log"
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

// statusPath is the kernel's account of the adapter.
const statusPath = "/proc/usbwifi"

// Present asks the kernel what is plugged in now.
func (d *wifiDevice) Present() (uint16, bool) {
	text, err := os.ReadFile(statusPath)
	if err != nil {
		return 0, false
	}
	return presentIn(string(text))
}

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

// systemRandom is the system's random numbers.
type systemRandom struct{}

func (systemRandom) Fill(b []byte) error {
	_, err := rand.Read(b)
	return err
}

// dirKeys keeps each network's key in a file of its own in one directory,
// readable by root alone. The file is named by the network's name in
// hexadecimal, so no name can leave the directory.
type dirKeys struct{ dir string }

func (k dirKeys) path(ssid string) string {
	return filepath.Join(k.dir, hex.EncodeToString([]byte(ssid))+".psk")
}

func (k dirKeys) Save(ssid string, psk [32]byte) error {
	if err := os.MkdirAll(k.dir, 0o700); err != nil {
		return err
	}
	return os.WriteFile(k.path(ssid), []byte(hex.EncodeToString(psk[:])+"\n"), 0o600)
}

func (k dirKeys) Load(ssid string) ([32]byte, error) {
	var psk [32]byte
	text, err := os.ReadFile(k.path(ssid)) // #nosec G304 -- the name is hexadecimal digits under this program's own directory
	if err != nil {
		return psk, fmt.Errorf("%w (%s)", errNoKey, ssid)
	}
	if n, err := hex.Decode(psk[:], []byte(strings.TrimSpace(string(text)))); err != nil || n != len(psk) {
		return psk, fmt.Errorf("%w (%s: its file is damaged)", errNoKey, ssid)
	}
	return psk, nil
}

// fileDesk is the service's desk: the settings file System Settings
// writes, and a directory where the service's status is written and a
// fresh list is asked for by making a file named "scan".
type fileDesk struct {
	settingsPath string
	dir          string
	last         string // the settings' text as Settings last read it
}

func (d *fileDesk) read() string {
	text, _ := os.ReadFile(d.settingsPath)
	return string(text)
}

func (d *fileDesk) Settings() settings {
	d.last = d.read()
	return parseSettings(d.last)
}

func (d *fileDesk) Changed() bool { return d.read() != d.last }

func (d *fileDesk) ScanAsked() bool {
	return os.Remove(filepath.Join(d.dir, "scan")) == nil
}

// Post writes the status beside its place and renames it there, so that
// nobody reads half of it. It is everybody's to read: it names networks,
// never a key.
func (d *fileDesk) Post(s status) {
	if err := os.MkdirAll(d.dir, 0o755); err != nil { // #nosec G301 -- the status is for every program to read
		return
	}
	beside := filepath.Join(d.dir, "status.new")
	if err := os.WriteFile(beside, []byte(formatStatus(s)), 0o644); err != nil { // #nosec G306 -- the same
		return
	}
	_ = os.Rename(beside, filepath.Join(d.dir, "status"))
}

// flagDesk is the desk of a run from the command line: the settings its
// flags made, which never change, and nobody to show a status to.
type flagDesk struct{ told settings }

func (d flagDesk) Settings() settings { return d.told }
func (flagDesk) Changed() bool        { return false }
func (flagDesk) ScanAsked() bool      { return false }
func (flagDesk) Post(status) {
	// Nobody reads a status from a run at the command line: its log says how it went.
}

// sharingFiles puts Internet sharing in force as /etc/rio/sharing.conf
// asks, by telling the kernel (/proc/net/sharing): what `rio-network
// policy` does for sharing, done here when the hotspot comes and goes,
// since a hotspot can only be shared to while it is there.
type sharingFiles struct {
	conf   string // the settings: sharing=on|off, input=<interface>, outputs=<interface,...>
	kernel string // where the kernel is told
	gate   string // where the kernel's gate for a welcome page is told (/proc/net/portal)
	logger *log.Logger
}

// Apply reads the settings and tells the kernel; a failure is written down, not more.
func (f sharingFiles) Apply() {
	text, _ := os.ReadFile(f.conf)
	if err := os.WriteFile(f.kernel, []byte(sharingWord(string(text))+"\n"), 0o600); err != nil {
		f.logger.Printf("Internet sharing was not put in force: %v", err)
	}
}

// Gate tells the kernel to gate the hotspot's interface for a welcome page, or to open it again.
func (f sharingFiles) Gate(on bool) {
	word := "off\n"
	if on {
		word = "on wlan0\n"
	}
	if err := os.WriteFile(f.gate, []byte(word), 0o600); err != nil && on {
		f.logger.Printf("the welcome page's gate was not set: %v", err)
	}
}
