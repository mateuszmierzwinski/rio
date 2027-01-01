// mtp reads a phone's or a camera's files over USB, in PTP or MTP (plan
// K10.4): who it is, what a folder holds, one file copied, every picture
// copied. It never writes to the device.
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ptp"
)

var (
	deviceFlag  = flag.Int("device", -1, "the device's number in /proc/usbbulk (default: the first that gives files)")
	storageFlag = flag.Int("storage", 0, "which of the device's storages, from 0")
)

const (
	classStillImage = 6
	classOwn        = 0xff
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options] [command]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Reads a phone's or a camera's files over USB (PTP, MTP).\n\n")
		fmt.Fprintf(os.Stderr, "Commands:\n  (none)                 who the device is, and its storages\n")
		fmt.Fprintf(os.Stderr, "  ls [folder]            what a folder holds\n  get <file> [to]        one file copied\n")
		fmt.Fprintf(os.Stderr, "  pictures <folder>      everything under DCIM copied into the folder\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

// choose picks the interface to speak to: the device asked for, or the
// first one that gives files (a still-image interface, then a maker's own
// with the MTP subclass).
func choose(all []usbbulk.Interface, device int) (usbbulk.Interface, error) {
	candidates := append(usbbulk.Matching(all, classStillImage, 1, 1), usbbulk.Matching(all, classOwn, classOwn, 0)...)
	for _, i := range candidates {
		if device < 0 || int(i.Device) == device {
			return i, nil
		}
	}
	return usbbulk.Interface{}, errNoDevice
}

// connect opens the kernel's node and the device's session.
func connect() (ptp.Device, ptp.DeviceInfo, func(), error) {
	list, err := os.ReadFile(usbbulk.ListPath)
	if err != nil {
		return nil, ptp.DeviceInfo{}, nil, err
	}
	at, err := choose(usbbulk.ParseInterfaces(string(list)), *deviceFlag)
	if err != nil {
		return nil, ptp.DeviceInfo{}, nil, err
	}
	node, err := os.OpenFile(usbbulk.DevicePath, os.O_RDWR, 0)
	if err != nil {
		return nil, ptp.DeviceInfo{}, nil, err
	}
	link, err := usbbulk.Open(node, at)
	if err != nil {
		_ = node.Close()
		return nil, ptp.DeviceInfo{}, nil, err
	}
	dev := ptp.NewDevice(link)
	info, err := dev.Open()
	if err != nil {
		_ = node.Close()
		return nil, ptp.DeviceInfo{}, nil, err
	}
	return dev, info, func() { _ = dev.Close(); _ = node.Close() }, nil
}

// commandsOf gives the commands by name.
func commandsOf(b *browser, info ptp.DeviceInfo) map[string]command {
	return map[string]command{
		"":         aboutCommand{b, info},
		"ls":       listCommand{b},
		"get":      getCommand{b},
		"pictures": picturesCommand{b},
	}
}

func main() {
	flag.Parse()
	name := flag.Arg(0)
	dev, info, done, err := connect()
	if err != nil {
		fmt.Fprintf(os.Stderr, "mtp: %v\n", err)
		os.Exit(1)
	}
	chosen, known := commandsOf(&browser{dev: dev, files: diskStore{}, out: os.Stdout, storage: *storageFlag}, info)[name]
	if !known {
		done()
		flag.Usage()
		os.Exit(2)
	}
	rest := flag.Args()
	if len(rest) > 0 {
		rest = rest[1:]
	}
	err = chosen.Run(rest)
	done()
	if errors.Is(err, errUsage) {
		flag.Usage()
		os.Exit(2)
	}
	if err != nil {
		fmt.Fprintf(os.Stderr, "mtp: %v\n", err)
		os.Exit(1)
	}
}
