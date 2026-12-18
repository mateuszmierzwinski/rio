package shell

import (
	"fmt"
	"io"
	"strconv"
	"strings"
)

type getoptsCmd struct{}

func (getoptsCmd) Help() string {
	return "getopts optstring name [args…]  parse options, one per call"
}

// Run takes the next option from the arguments (the positional parameters
// by default) into name, with its argument in OPTARG, advancing OPTIND.
// Status 1 when the options are over.
func (getoptsCmd) Run(s *Shell, args []string, _, _ io.Writer) int {
	if len(args) < 3 {
		s.errorf("getopts: usage: getopts optstring name [arg ...]")
		return 2
	}
	g := &getopter{s: s, spec: args[1], name: args[2], args: s.params}
	if len(args) > 3 {
		g.args = args[3:]
	}
	return g.next()
}

// getopter is one call of getopts.
type getopter struct {
	s    *Shell
	spec string
	name string
	args []string
}

// next finds the next option, or reports the end.
func (g *getopter) next() int {
	optind := g.optind()
	if optind > len(g.args) || g.s.getopts.pos == 0 && !isOptionWord(g.args[optind-1]) {
		return g.end(optind, false)
	}
	if g.s.getopts.pos == 0 && g.args[optind-1] == "--" {
		return g.end(optind, true)
	}
	if g.s.getopts.pos == 0 {
		g.s.getopts.pos = 1
	}
	arg := g.args[optind-1]
	c := arg[g.s.getopts.pos]
	g.s.getopts.pos++
	if g.s.getopts.pos >= len(arg) {
		optind, g.s.getopts.pos = optind+1, 0
	}
	return g.option(c, arg, optind)
}

// optind is OPTIND; a change made by the script restarts the scan.
func (g *getopter) optind() int {
	v, _ := g.s.vars.get("OPTIND")
	n, err := strconv.Atoi(v)
	if err != nil || n < 1 {
		n = 1
	}
	if n != g.s.getopts.optind {
		g.s.getopts = getoptsState{optind: n}
	}
	return n
}

// option handles the option letter c, now that OPTIND would be optind.
func (g *getopter) option(c byte, arg string, optind int) int {
	idx := strings.IndexByte(g.spec, c)
	if c == ':' || idx < 0 {
		g.problem("illegal option", c, "?")
		g.setIndex(optind)
		return 0
	}
	if idx+1 < len(g.spec) && g.spec[idx+1] == ':' {
		var ok bool
		if optind, ok = g.optionArg(arg, optind); !ok {
			g.problem("option requires an argument", c, ":")
			g.setIndex(optind)
			return 0
		}
	} else {
		_ = g.s.vars.unset("OPTARG")
	}
	g.set(g.name, string(c))
	g.setIndex(optind)
	return 0
}

// optionArg takes an option's argument: the rest of this word, or the
// next word. It returns the new OPTIND and false when there is none.
func (g *getopter) optionArg(arg string, optind int) (int, bool) {
	if g.s.getopts.pos > 0 {
		g.set("OPTARG", arg[g.s.getopts.pos:])
		g.s.getopts.pos = 0
		return optind + 1, true
	}
	if optind > len(g.args) {
		return optind, false
	}
	g.set("OPTARG", g.args[optind-1])
	return optind + 1, true
}

// problem reports a bad option: silently (a leading : in optstring) with
// the letter in OPTARG, otherwise on standard error.
func (g *getopter) problem(msg string, c byte, silentName string) {
	if strings.HasPrefix(g.spec, ":") {
		g.set(g.name, silentName)
		g.set("OPTARG", string(c))
		return
	}
	_, _ = fmt.Fprintf(g.s.fds.writer(2), "%s: %s -- %c\n", g.s.arg0, msg, c)
	g.set(g.name, "?")
	_ = g.s.vars.unset("OPTARG")
}

// end finishes the options: name is ?, and OPTIND points past a "--".
func (g *getopter) end(optind int, dashes bool) int {
	if dashes {
		optind++
	}
	g.set(g.name, "?")
	g.setIndex(optind)
	g.s.getopts.pos = 0
	return 1
}

// setIndex sets OPTIND and remembers it as the one the position belongs to.
func (g *getopter) setIndex(optind int) {
	g.set("OPTIND", strconv.Itoa(optind))
	g.s.getopts.optind = optind
}

// set assigns a variable getopts owns, ignoring a readonly refusal.
func (g *getopter) set(name, value string) { _ = g.s.setVar(name, value) }

// isOptionWord reports whether a word starts options: -x, not - or a word.
func isOptionWord(w string) bool { return len(w) > 1 && w[0] == '-' }

type umaskCmd struct{}

func (umaskCmd) Help() string { return "umask [-S] [mode]   the mask for files the shell creates" }

// Run prints or sets the mask. The board's kernel has no umask(2), so the
// mask applies to files the shell itself creates (redirections).
func (umaskCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	ops := args[1:]
	symbolic := len(ops) > 0 && ops[0] == "-S"
	if symbolic {
		ops = ops[1:]
	}
	if len(ops) == 0 {
		return s.printUmask(out, symbolic)
	}
	mask, ok := parseUmask(ops[0], s.umask)
	if !ok {
		s.errorf("umask: %s: invalid symbolic mode operator", ops[0])
		return 1
	}
	s.umask = mask
	return 0
}

// printUmask prints the mask as 0022, or as u=rwx,g=rx,o=rx with -S.
func (s *Shell) printUmask(out io.Writer, symbolic bool) int {
	if !symbolic {
		return s.writeOut(out, "umask", fmt.Sprintf("%04o\n", s.umask))
	}
	perms := make([]string, 3)
	for i, who := range []string{"u", "g", "o"} {
		allowed := ^s.umask >> (uint(2-i) * 3) & 7
		perms[i] = who + "=" + permLetters(allowed)
	}
	return s.writeOut(out, "umask", strings.Join(perms, ",")+"\n")
}

// parseUmask reads an octal mask, or a symbolic one (u=rwx,g-w,o=) applied
// to the current mask.
func parseUmask(spec string, cur uint32) (uint32, bool) {
	if v, err := strconv.ParseUint(spec, 8, 32); err == nil {
		return uint32(v) & 0o777, v <= 0o777
	}
	allowed := ^cur & 0o777
	for _, clause := range strings.Split(spec, ",") {
		var ok bool
		if allowed, ok = applySymbolic(clause, allowed, 0o777); !ok {
			return cur, false
		}
	}
	return ^allowed & 0o777, true
}

// applySymbolic applies one clause, who op perms, to permission bits;
// noWho is the set of bits a clause naming nobody affects.
func applySymbolic(clause string, perm, noWho uint32) (uint32, bool) {
	rest := strings.TrimLeft(clause, "ugoa")
	who := clause[:len(clause)-len(rest)]
	if rest == "" || strings.IndexByte("=+-", rest[0]) < 0 || strings.Trim(rest[1:], "rwx") != "" {
		return perm, false
	}
	affected := whoBits(who)
	if who == "" {
		affected = noWho
	}
	bits := affected & permBits(rest[1:])
	switch rest[0] {
	case '=':
		return perm&^affected | bits, true
	case '+':
		return perm | bits, true
	}
	return perm &^ bits, true
}

// whoBits is the permission bits of u, g and o (all of them for a).
func whoBits(who string) uint32 {
	if strings.Contains(who, "a") {
		return 0o777
	}
	var bits uint32
	for _, c := range who {
		bits |= 0o7 << (3 * strings.IndexRune("ogu", c))
	}
	return bits
}

// permBits spreads r, w and x over all three classes.
func permBits(perms string) uint32 {
	var one uint32
	for _, c := range perms {
		one |= 4 >> strings.IndexRune("rwx", c)
	}
	return one * 0o111
}

// permLetters is 0-7 as rwx letters.
func permLetters(p uint32) string {
	var b strings.Builder
	for i, c := range "rwx" {
		if p&(4>>i) != 0 {
			b.WriteRune(c)
		}
	}
	return b.String()
}
