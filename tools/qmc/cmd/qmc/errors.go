package main

import "errors"

// The flag values this program refuses, as named errors so that the check
// reads as a list of refusals rather than as a wall of messages (Rule
// 8.3).
var (
	// errNoAddress is an empty -addr. There is no discovery and no
	// default worth guessing: a console that watched whatever answered
	// would be worse than one that asks.
	errNoAddress = errors.New("-addr is required: the board's host:port")
	// errNonPositive is a zero or negative interval, timeout or retry. A
	// zero interval would read the board as fast as the network allows,
	// which is a denial of service aimed at the machine being measured.
	errNonPositive = errors.New("-interval, -timeout and -retry must all be positive")
	// errBackoffTooShort is a -backoff below -retry, which would make the
	// cap shorter than the first wait and the backoff meaningless.
	errBackoffTooShort = errors.New("-backoff must be at least -retry")
)
