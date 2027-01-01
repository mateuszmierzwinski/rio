// mtpcheck is the whole path to a device that gives files, checking
// itself (plan K10.4): the kernel's /dev/usbbulk, the adapter, the PTP
// session. It is run as /init under QEMU with the emulator's MTP device,
// whose folder kernel/test/mtp_qemu_test.sh fills with the files looked for
// here, and exits 0 only when every one of them came across whole.
package main

import (
	"bytes"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ptp"
)

const (
	stillImage = 6
	bigBytes   = 300_000 // big.bin: over nine transfers, and not a whole number of packets
	evenBytes  = 65_536  // even.bin: a whole number of packets and of transfers
)

// pattern is the contents the script writes: byte i is i*7+seed.
func pattern(n int, seed byte) []byte {
	out := make([]byte, n)
	for i := range out {
		out[i] = byte(i*7) + seed
	}
	return out
}

// expected gives each file looked for and what it must hold.
func expected() map[string][]byte {
	return map[string][]byte{
		"hello.txt":      []byte("hello from the host\n"),
		"big.bin":        pattern(bigBytes, 1),
		"even.bin":       pattern(evenBytes, 2),
		"DCIM/IMG_1.JPG": pattern(5000, 3),
	}
}

// connect opens the first device that gives files.
func connect() (ptp.Device, error) {
	list, err := os.ReadFile(usbbulk.ListPath)
	if err != nil {
		return nil, err
	}
	found := usbbulk.Matching(usbbulk.ParseInterfaces(string(list)), stillImage, 1, 1)
	if len(found) == 0 {
		return nil, fmt.Errorf("no device that gives files in:\n%s", list)
	}
	node, err := os.OpenFile(usbbulk.DevicePath, os.O_RDWR, 0)
	if err != nil {
		return nil, err
	}
	link, err := usbbulk.Open(node, found[0])
	if err != nil {
		return nil, err
	}
	return ptp.NewDevice(link), nil
}

// check fetches every file looked for and compares it.
func check(dev ptp.Device) error {
	info, err := dev.Open()
	if err != nil {
		return fmt.Errorf("open: %w", err)
	}
	fmt.Printf("mtpcheck: device %q by %q\n", info.Model, info.Manufacturer)
	storages, err := dev.Storages()
	if err != nil {
		return fmt.Errorf("storages: %w", err)
	}
	for name, want := range expected() {
		o, err := ptp.Find(dev, storages[0].ID, name)
		if err != nil {
			return fmt.Errorf("%s: %w", name, err)
		}
		var got bytes.Buffer
		n, err := dev.Fetch(o.Handle, &got)
		if err != nil || !bytes.Equal(got.Bytes(), want) {
			return fmt.Errorf("%s: %d bytes of %d, the same: %v, %v", name, n, len(want), bytes.Equal(got.Bytes(), want), err)
		}
		fmt.Printf("mtpcheck: %s ok %d\n", name, n)
	}
	if _, err := ptp.Find(dev, storages[0].ID, "nothing.here"); err == nil {
		return fmt.Errorf("a file that is not there was found")
	}
	return dev.Close()
}

func main() {
	dev, err := connect()
	if err == nil {
		err = check(dev)
	}
	if err != nil {
		fmt.Printf("mtpcheck: FAIL %v\n", err)
		os.Exit(1)
	}
	fmt.Println("mtpcheck: all ok")
}
