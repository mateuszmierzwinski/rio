package main

import "errors"

var (
	// errNoServers is a -servers flag with nothing in it.
	errNoServers = errors.New("no time server given")
	// errNoAnswerInTime is the boot wait running out before any server answered.
	errNoAnswerInTime = errors.New("no time server answered within the boot wait")
)
