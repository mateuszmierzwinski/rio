package main

import "errors"

var (
	// errUsage is a command line that names no command this program has.
	errUsage = errors.New("usage")
	// errNoDevice is no phone or camera the kernel lists.
	errNoDevice = errors.New("no phone or camera is plugged in (or it shows no file-transfer interface)")
	// errNoStorage is a storage number the device does not have.
	errNoStorage = errors.New("the device has no storage of that number")
	// errIsFolder is a folder named where a file is wanted.
	errIsFolder = errors.New("that is a folder; name a file, or use pictures")
	// errTooDeep is a folder tree deeper than this program walks.
	errTooDeep = errors.New("the folders are nested too deep")
)
