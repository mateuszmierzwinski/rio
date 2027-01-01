package main

import "errors"

var (
	// errUsage is a command line that names no command this program has.
	errUsage = errors.New("usage")
	// errNoDevice is no device that shows the interface wanted.
	errNoDevice = errors.New("no such device is plugged in")
)
