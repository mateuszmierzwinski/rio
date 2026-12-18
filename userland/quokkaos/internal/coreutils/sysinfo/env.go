package sysinfo

import (
	"context"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// statusEnvFailure is env's own failure (a bad option), as GNU's 125, so
// it is told apart from the command's statuses.
const statusEnvFailure = 125

// envTool runs a command in a changed environment, or prints the
// environment, as GNU env: -i (start empty), -u NAME (remove), -0 (NUL
// after each printed entry), NAME=VALUE (set). The command is looked for on
// the new environment's PATH (see findProgram) and executed.
type envTool struct{}

func (envTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, err := parseEnvArgs(args)
	if err != nil {
		return usageFail(env, "env", err.Error(), statusEnvFailure)
	}
	environ, bad := buildEnviron(env.Environ, o)
	if bad != "" {
		return usageFail(env, "env", "cannot unset "+coreutils.QuoteAlways(bad)+": Invalid argument", statusEnvFailure)
	}
	if len(o.command) == 0 {
		return printEnviron(env, "env", environ, o.null)
	}
	if o.null {
		return usageFail(env, "env", "cannot specify --null (-0) with command", statusEnvFailure)
	}
	path, ok := lookupEnv(environ, "PATH")
	if !ok {
		path = defaultPath
	}
	return runProgram(env, "env", o.command, environ, path)
}

// parseEnvArgs reads env's options up to the first word that is not one,
// then its NAME=VALUE words, then the command. Unlike other commands its
// options stop at the first operand: what follows is the command's.
func parseEnvArgs(args []string) (envOptions, error) {
	var o envOptions
	i := 0
	for i < len(args) && isEnvOptionWord(args[i]) {
		if args[i] == "--" {
			i++
			break
		}
		used, err := o.option(args[i], args[i+1:])
		if err != nil {
			return o, err
		}
		i += 1 + used
	}
	for i < len(args) && strings.Contains(args[i], "=") {
		o.assigns = append(o.assigns, args[i])
		i++
	}
	o.command = args[i:]
	return o, nil
}

// option applies one option word; it returns how many of the following
// words it took as its value.
func (o *envOptions) option(word string, rest []string) (int, error) {
	switch {
	case word == "-" || word == "--ignore-environment":
		o.ignore = true
	case word == "--null":
		o.null = true
	case strings.HasPrefix(word, "--unset="):
		o.unset = append(o.unset, strings.TrimPrefix(word, "--unset="))
	case word == "--unset":
		return o.unsetNext(word, rest)
	case strings.HasPrefix(word, "--"):
		return 0, errUnrecognized(word)
	default:
		return o.shortCluster(word[1:], rest)
	}
	return 0, nil
}

// shortCluster applies -i, -0 and -u (whose value is the rest of the word
// or the next word), clustered as getopt allows.
func (o *envOptions) shortCluster(letters string, rest []string) (int, error) {
	for i := 0; i < len(letters); i++ {
		switch letters[i] {
		case 'i':
			o.ignore = true
		case '0':
			o.null = true
		case 'u':
			if i+1 < len(letters) {
				o.unset = append(o.unset, letters[i+1:])
				return 0, nil
			}
			return o.unsetNext("-u", rest)
		default:
			return 0, errInvalidLetter(letters[i])
		}
	}
	return 0, nil
}

// unsetNext takes the next word as -u's NAME.
func (o *envOptions) unsetNext(word string, rest []string) (int, error) {
	if len(rest) == 0 {
		return 0, errNeedsArgument(word)
	}
	o.unset = append(o.unset, rest[0])
	return 1, nil
}

// buildEnviron is the environment the command gets: the current one (or
// none with -i), the -u names removed, the assignments applied. bad is a
// -u NAME holding '=', which env refuses.
func buildEnviron(current []string, o envOptions) ([]string, string) {
	var environ []string
	if !o.ignore {
		environ = append(environ, current...)
	}
	for _, name := range o.unset {
		if name == "" || strings.Contains(name, "=") {
			return nil, name
		}
		environ = withoutVar(environ, name)
	}
	for _, a := range o.assigns {
		name, _, _ := strings.Cut(a, "=")
		environ = append(withoutVar(environ, name), a)
	}
	return environ, ""
}

// printEnviron prints each entry with a newline, or a NUL with null.
func printEnviron(env *coreutils.Env, name string, entries []string, null bool) int {
	var b strings.Builder
	for _, e := range entries {
		b.WriteString(e)
		b.WriteByte(terminator(null))
	}
	return emit(env, name, b.String())
}
