package printfmt

import "strings"

// Echo is what echo prints for args, as GNU's echo and bash's builtin
// both do: leading words made only of -n (no newline), -e (escapes) and -E
// (no escapes) are options, everything after them is printed, joined by
// spaces. With -e a \c ends all output, the newline included.
func Echo(args []string) string {
	words, o := EchoOptionsOf(args)
	text := strings.Join(words, " ")
	if o.Escapes {
		var stop bool
		if text, stop = ExpandEscapes(text); stop {
			return text
		}
	}
	if o.Newline {
		text += "\n"
	}
	return text
}

// EchoOptionsOf takes echo's leading option words off args (clusters such
// as -ne included; anything else, an unknown option too, ends them) and
// returns the rest with the options they set.
func EchoOptionsOf(args []string) ([]string, EchoOptions) {
	o := EchoOptions{Newline: true}
	for len(args) > 0 && isEchoOption(args[0]) {
		for _, c := range args[0][1:] {
			o.apply(c)
		}
		args = args[1:]
	}
	return args, o
}

// apply sets the option letter c.
func (o *EchoOptions) apply(c rune) {
	switch c {
	case 'n':
		o.Newline = false
	case 'e':
		o.Escapes = true
	case 'E':
		o.Escapes = false
	}
}
