package printfmt

import (
	"fmt"
	"strconv"
	"strings"
)

// verbs is every conversion printf has, by its letter.
var verbs = map[byte]verb{
	'd': intVerb{goVerb: 'd'}, 'i': intVerb{goVerb: 'd'},
	'u': intVerb{goVerb: 'd', unsigned: true}, 'o': intVerb{goVerb: 'o', unsigned: true},
	'x': intVerb{goVerb: 'x', unsigned: true}, 'X': intVerb{goVerb: 'X', unsigned: true},
	'e': floatVerb{goVerb: 'e'}, 'E': floatVerb{goVerb: 'E'}, 'f': floatVerb{goVerb: 'f'},
	'F': floatVerb{goVerb: 'F'}, 'g': floatVerb{goVerb: 'g'}, 'G': floatVerb{goVerb: 'G'},
	's': stringVerb{}, 'c': charVerb{}, 'b': escapeVerb{}, 'q': quoteVerb{},
}

// render prints an integer argument; o, u, x and X show it as unsigned.
func (v intVerb) render(f *formatter, cs convSpec) bool {
	a := f.arg()
	n, ok := parseCInt(a)
	if !ok {
		f.errs = append(f.errs, a+": invalid number")
	}
	if v.unsigned {
		_, _ = fmt.Fprintf(&f.out, cs.goFormat(v.goVerb), uint64(n)) // #nosec G115 -- C's printf shows a negative as its unsigned bits
		return ok
	}
	_, _ = fmt.Fprintf(&f.out, cs.goFormat(v.goVerb), n)
	return ok
}

// render prints a floating-point argument; %g defaults to C's precision 6.
func (v floatVerb) render(f *formatter, cs convSpec) bool {
	a := strings.TrimSpace(f.arg())
	x, err := strconv.ParseFloat(a, 64)
	if err != nil && a != "" {
		f.errs = append(f.errs, a+": invalid number")
	}
	if !cs.hasPrec && (v.goVerb == 'g' || v.goVerb == 'G') {
		cs.hasPrec, cs.precision = true, "6"
	}
	_, _ = fmt.Fprintf(&f.out, cs.goFormat(v.goVerb), x)
	return err == nil
}

// render prints a string argument.
func (stringVerb) render(f *formatter, cs convSpec) bool {
	_, _ = fmt.Fprintf(&f.out, cs.goFormat('s'), f.arg())
	return true
}

// render prints the first byte of the argument (a NUL for an empty one).
func (charVerb) render(f *formatter, cs convSpec) bool {
	a := f.arg()
	c := "\x00"
	if a != "" {
		c = a[:1]
	}
	cs.hasPrec = false
	_, _ = fmt.Fprintf(&f.out, cs.goFormat('s'), c)
	return true
}

// render prints an argument with its backslash escapes expanded; a \c in
// it ends all output.
func (escapeVerb) render(f *formatter, cs convSpec) bool {
	text, stop := expandEscapes(f.arg(), true)
	_, _ = fmt.Fprintf(&f.out, cs.goFormat('s'), text)
	f.stop = stop
	return true
}

// render prints an argument quoted so a shell reads it back as one word.
func (quoteVerb) render(f *formatter, cs convSpec) bool {
	cs.hasPrec = false
	_, _ = fmt.Fprintf(&f.out, cs.goFormat('s'), shellQuote(f.arg()))
	return true
}
