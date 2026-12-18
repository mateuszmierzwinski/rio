// Package env builds the environment a service runs with.
//
// **Init's own environment is never inherited.** A service's environment is
// constructed from a known base, so what a service sees does not depend on
// how init was started — which is the difference between a board that boots
// the same way twice and one that does not.
package env

import (
	"fmt"
	"sort"
	"strings"
)

// Base is the minimal environment every service starts from.
//
// Three variables, and each is here because something ordinary breaks
// without it rather than because it is traditional. PATH is for a service
// that execs a helper by name; HOME is for anything that writes a dotfile;
// USER is what a program reports about itself in its own logs.
func Base(home, user string) map[string]string {
	return map[string]string{
		"PATH": "/usr/sbin:/usr/bin:/sbin:/bin",
		"HOME": home,
		"USER": user,
	}
}

// Merge layers the three sources in their defined precedence: the base
// first, then the service file's [env], then conf.d.
//
// **conf.d wins because the admin owns it and the package owns init.d.** An
// upgrade replaces the service file and must not silently discard a local
// setting; that is the whole reason the two files are separate.
//
// Later layers see earlier ones for ${VAR} purposes, which is why this
// expands as it merges rather than afterwards: a conf.d value referring to a
// service-file value is the normal case, and the reverse must not work.
func Merge(base, fileEnv, confd map[string]string) (map[string]string, error) {
	out := make(map[string]string, len(base)+len(fileEnv)+len(confd))
	for k, v := range base {
		out[k] = v
	}
	for _, layer := range []map[string]string{fileEnv, confd} {
		if err := apply(out, layer); err != nil {
			return nil, err
		}
	}
	return out, nil
}

// apply adds one layer, expanding each value against what is already
// defined. Keys within a layer are applied in sorted order so that a file
// which refers to its own sibling behaves the same on every boot — map
// iteration order would otherwise make the result depend on chance.
func apply(out, layer map[string]string) error {
	for _, k := range sortedKeys(layer) {
		if err := checkName(k); err != nil {
			return err
		}
		expanded, err := Expand(layer[k], out)
		if err != nil {
			return fmt.Errorf("%s: %w", k, err)
		}
		out[k] = expanded
	}
	return nil
}

// Expand replaces ${VAR} with values already defined, and nothing else.
//
// **No shell expansion.** `$VAR` without braces is literal, `$(cmd)` is
// literal, and a backslash is literal: there is no shell on this system and
// a value that looked like it would be expanded but was not is worse than
// one that plainly is not. Only the braced form is substituted, and only
// from keys already in the merged table — a forward reference is an error
// rather than an empty string, because an empty string is what a
// misconfigured service silently runs with.
func Expand(value string, defined map[string]string) (string, error) {
	var b strings.Builder
	for {
		before, rest, found := strings.Cut(value, "${")
		b.WriteString(before)
		if !found {
			return b.String(), nil
		}
		name, after, closed := strings.Cut(rest, "}")
		if !closed {
			return "", &UnterminatedError{Value: value}
		}
		got, ok := defined[name]
		if !ok {
			return "", &UndefinedError{Name: name}
		}
		b.WriteString(got)
		value = after
	}
}

// Flatten is the environment as execve wants it: KEY=VALUE, sorted.
//
// Sorted so that two boots of the same configuration produce byte-identical
// environments, which is what makes a difference in behaviour attributable
// to something other than map iteration order.
func Flatten(m map[string]string) []string {
	out := make([]string, 0, len(m))
	for _, k := range sortedKeys(m) {
		out = append(out, k+"="+m[k])
	}
	return out
}

func sortedKeys(m map[string]string) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	return keys
}

// checkName refuses a name execve could not carry.
//
// An empty name, or one containing '=' or a NUL, produces an environment
// entry that cannot be parsed back apart — and the kernel would accept it,
// so nothing downstream would complain.
func checkName(name string) error {
	if name == "" {
		return &BadNameError{Name: name, Why: "empty"}
	}
	if strings.ContainsAny(name, "=\x00") {
		return &BadNameError{Name: name, Why: "contains = or NUL"}
	}
	return nil
}
