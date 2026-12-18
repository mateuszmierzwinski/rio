package proto

import (
	"errors"
	"strconv"
)

// ErrTooLarge is a document bigger than MaxBody. It is refused before it is
// parsed: a parser is where a length from the network does damage.
var ErrTooLarge = errors.New("qmc: reply is larger than this client will read")

// ErrVersion is a document from an API version this build does not speak.
// It is a named type because the two ends are deployed separately — the
// daemon lives on a board that is reflashed by hand — so "your console and
// your daemon disagree" is the one error that must say both numbers.
type ErrVersion struct{ Got int }

// Error names both versions, because the number that is wrong is useless
// without the number that is expected.
func (e *ErrVersion) Error() string {
	return "qmc: this build speaks API v" + strconv.Itoa(Version) +
		" and the daemon answered v" + strconv.Itoa(e.Got)
}
