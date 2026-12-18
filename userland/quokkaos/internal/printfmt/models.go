package printfmt

import "strings"

// formatter expands a printf format against its arguments. Errors in
// arguments are collected and printing goes on, as printf does; a bad
// format stops it.
type formatter struct {
	args []string
	next int
	out  strings.Builder
	errs []string
	bad  bool // the format is invalid
	stop bool // \c in a %b argument: no more output at all
	used bool // this pass consumed an argument
}

// convSpec is one parsed %… conversion.
type convSpec struct {
	flags     string
	width     string
	precision string
	hasPrec   bool
	verb      byte
}

// The conversions, one type per kind.
type (
	// intVerb is %d %i %u %o %x %X; the unsigned ones show a negative
	// number as its unsigned bits.
	intVerb struct {
		goVerb   byte
		unsigned bool
	}
	// floatVerb is %e %E %f %F %g %G.
	floatVerb struct{ goVerb byte }
	// stringVerb is %s.
	stringVerb struct{}
	// charVerb is %c.
	charVerb struct{}
	// escapeVerb is %b.
	escapeVerb struct{}
	// quoteVerb is %q.
	quoteVerb struct{}
)

// EchoOptions are echo's -n, -e and -E: whether a newline ends the output
// and whether backslash escapes are interpreted.
type EchoOptions struct {
	Newline bool
	Escapes bool
}
