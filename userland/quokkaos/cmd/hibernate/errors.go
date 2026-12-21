package main

import "errors"

// errUnknownMode is returned for a -mode other than shutdown, reboot or test.
var errUnknownMode = errors.New("unknown mode: want shutdown, reboot or test")

// errNotRoot is returned when the caller is not root: the kernel would refuse too.
var errNotRoot = errors.New("only root may hibernate")
