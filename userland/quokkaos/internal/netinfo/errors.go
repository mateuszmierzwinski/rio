package netinfo

import (
	"errors"
	"fmt"
)

// Errors the parsers report.
var (
	// errBadLine is a line that does not have the format's fields.
	errBadLine = errors.New("malformed line")
	// errBadAddress is a hex address of the wrong length or not hex.
	errBadAddress = errors.New("malformed address")
	// errNoAck is a change request the kernel did not answer.
	errNoAck = errors.New("no answer from the kernel")
)

// quoted is err with the text it was about, quoted: a line or an address
// from a /proc file, which may hold anything.
func quoted(err error, text string) error {
	return fmt.Errorf("%w: %q", err, text)
}
