// adb and fastboot in one program, by the name it is run under (plan
// K10.4): Android's debugger, far enough to find a device and run a command
// on it, and its boot loader, far enough to find one and ask it things.
// Neither writes to a device's storage: no push, no flash, no erase.
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"
	"path/filepath"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/usbbulk"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adb"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/fastboot"
)

var (
	deviceFlag = flag.Int("device", -1, "the device's number in /proc/usbbulk (default: the first)")
	keyFlag    = flag.String("key", "/root/.android/adbkey", "adb: this computer's key, made the first time")
)

const keyName = "root@rio"

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: adb [options] devices | shell <command>\n")
		fmt.Fprintf(os.Stderr, "       fastboot [options] devices | getvar <name> | reboot | continue\n\n")
		fmt.Fprintf(os.Stderr, "Android's debugger and boot loader over USB. Nothing is written to a device's storage.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

// listed reads what the kernel lets a program open.
func listed() ([]usbbulk.Interface, error) {
	text, err := os.ReadFile(usbbulk.ListPath)
	if err != nil {
		return nil, err
	}
	return usbbulk.ParseInterfaces(string(text)), nil
}

// linkTo opens the kernel's node and the interface of the protocol asked for.
func linkTo(all []usbbulk.Interface, protocol int) (usbbulk.Link, error) {
	at, err := pick(all, protocol, *deviceFlag)
	if err != nil {
		return nil, err
	}
	node, err := os.OpenFile(usbbulk.DevicePath, os.O_RDWR, 0)
	if err != nil {
		return nil, err
	}
	return usbbulk.Open(node, at)
}

// adbCommand gives the debugger's command named.
func adbCommand(name string, all []usbbulk.Interface) (command, error) {
	if name == "devices" {
		return devicesCommand{all, protocolAdb, os.Stdout}, nil
	}
	if name != "shell" {
		return nil, errUsage
	}
	link, err := linkTo(all, protocolAdb)
	if err != nil {
		return nil, err
	}
	return shellCommand{adb.NewClient(link, newKeyFile(*keyFlag, keyName), os.Stderr), os.Stdout}, nil
}

// fastbootCommand gives the boot loader's command named.
func fastbootCommand(name string, all []usbbulk.Interface) (command, error) {
	if name == "devices" {
		return devicesCommand{all, protocolFastboot, os.Stdout}, nil
	}
	if name != "getvar" && name != "reboot" && name != "continue" {
		return nil, errUsage
	}
	link, err := linkTo(all, protocolFastboot)
	if err != nil {
		return nil, err
	}
	client := fastboot.NewClient(link)
	if name == "getvar" {
		return getvarCommand{client, os.Stdout}, nil
	}
	return plainCommand{client, name, os.Stdout}, nil
}

// run finds the command and runs it.
func run(program string, args []string) error {
	if len(args) == 0 {
		return errUsage
	}
	all, err := listed()
	if err != nil {
		return err
	}
	makers := map[string]func(string, []usbbulk.Interface) (command, error){"adb": adbCommand, "fastboot": fastbootCommand}
	maker, known := makers[program]
	if !known {
		return errUsage
	}
	chosen, err := maker(args[0], all)
	if err != nil {
		return err
	}
	return chosen.Run(args[1:])
}

func main() {
	flag.Parse()
	program := filepath.Base(os.Args[0])
	err := run(program, flag.Args())
	if errors.Is(err, errUsage) {
		flag.Usage()
		os.Exit(2)
	}
	if err != nil {
		fmt.Fprintf(os.Stderr, "%s: %v\n", program, err)
		os.Exit(1)
	}
}
