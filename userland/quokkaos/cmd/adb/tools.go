package main

import (
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adb"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/fastboot"
)

// The interfaces the two programs speak to: Android's own class, its
// subclass, and the protocol that tells the debugger from the boot loader.
const (
	classOwn         = 0xff
	subclassAndroid  = 0x42
	protocolAdb      = 1
	protocolFastboot = 3
)

// pick gives the interface of the protocol asked for, on the device asked
// for (negative: the first).
func pick(all []usbbulk.Interface, protocol, device int) (usbbulk.Interface, error) {
	for _, i := range usbbulk.Matching(all, classOwn, subclassAndroid, protocol) {
		if device < 0 || int(i.Device) == device {
			return i, nil
		}
	}
	return usbbulk.Interface{}, errNoDevice
}

// devicesCommand lists the devices that show the protocol's interface.
type devicesCommand struct {
	all      []usbbulk.Interface
	protocol int
	out      io.Writer
}

// Run prints a line a device.
func (c devicesCommand) Run([]string) error {
	for _, i := range usbbulk.Matching(c.all, classOwn, subclassAndroid, c.protocol) {
		_, _ = fmt.Fprintf(c.out, "device %d\t%04x:%04x\n", i.Device, i.Vendor, i.Product)
	}
	return nil
}

// shellCommand runs a command on the device through its debugger.
type shellCommand struct {
	client adb.Client
	out    io.Writer
}

// Run connects, says who answered, and runs the words as one command.
func (c shellCommand) Run(args []string) error {
	if len(args) == 0 {
		return errUsage
	}
	if _, err := c.client.Connect(); err != nil {
		return err
	}
	return c.client.Shell(strings.Join(args, " "), c.out)
}

// getvarCommand asks the boot loader for a variable.
type getvarCommand struct {
	client fastboot.Client
	out    io.Writer
}

// Run prints the variable, and the lines a boot loader sends for "all".
func (c getvarCommand) Run(args []string) error {
	if len(args) != 1 {
		return errUsage
	}
	value, infos, err := c.client.Command("getvar:" + args[0])
	for _, line := range infos {
		_, _ = fmt.Fprintln(c.out, line)
	}
	if err != nil {
		return err
	}
	if value != "" {
		_, _ = fmt.Fprintf(c.out, "%s: %s\n", args[0], value)
	}
	return nil
}

// plainCommand sends the boot loader a command that takes no argument and
// changes nothing on its storage: reboot, continue.
type plainCommand struct {
	client fastboot.Client
	word   string
	out    io.Writer
}

// Run sends the word.
func (c plainCommand) Run([]string) error {
	answer, _, err := c.client.Command(c.word)
	if err != nil {
		return err
	}
	_, _ = fmt.Fprintf(c.out, "%s: done %s\n", c.word, answer)
	return nil
}
