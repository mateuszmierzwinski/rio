package fields

import (
	"flag"
	"strings"
)

// optString is a string option that remembers whether it was given, so an
// empty value (-t ”) differs from none.
type optString struct {
	val string
	set bool
}

// String is the value, for the flag package.
func (o *optString) String() string {
	if o == nil {
		return ""
	}
	return o.val
}

// Set records the value as given.
func (o *optString) Set(v string) error {
	o.val, o.set = v, true
	return nil
}

// stringList is a repeatable option collecting each value in order (sort -k).
type stringList []string

// String is the values, for the flag package.
func (l *stringList) String() string {
	if l == nil {
		return ""
	}
	return strings.Join(*l, " ")
}

// Set appends one more value.
func (l *stringList) Set(v string) error {
	*l = append(*l, v)
	return nil
}

// boolOption binds p to each of names: a short letter and its GNU long names.
func boolOption(fs *flag.FlagSet, p *bool, usage string, names ...string) {
	for _, n := range names {
		fs.BoolVar(p, n, false, usage)
	}
}

// varOption binds v to each of names, as boolOption does for a bool.
func varOption(fs *flag.FlagSet, v flag.Value, usage string, names ...string) {
	for _, n := range names {
		fs.Var(v, n, usage)
	}
}
