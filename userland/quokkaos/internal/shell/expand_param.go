package shell

import (
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// paramHandlers is each ${x…} form by operator.
var paramHandlers = map[syntax.ParamOp]paramHandler{
	syntax.ParamPlain:          plainParam{},
	syntax.ParamLength:         lengthParam{},
	syntax.ParamDefault:        defaultParam{},
	syntax.ParamAssign:         assignParam{},
	syntax.ParamAlternate:      alternateParam{},
	syntax.ParamError:          errorParam{},
	syntax.ParamTrimPrefix:     trimParam{},
	syntax.ParamTrimPrefixLong: trimParam{long: true},
	syntax.ParamTrimSuffix:     trimParam{suffix: true},
	syntax.ParamTrimSuffixLong: trimParam{suffix: true, long: true},
	syntax.ParamBad:            badParam{},
}

// VisitParam expands a parameter: "$@" and "$*" by their own rules, any
// other through the handler for its form.
func (e *expander) VisitParam(p *syntax.ParamExp) error {
	if (p.Name == "@" || p.Name == "*") && p.Op == syntax.ParamPlain {
		return e.positional(p.Name)
	}
	value, set := e.s.paramValue(p.Name)
	return paramHandlers[p.Op].expand(e, paramRef{exp: p, value: value, set: set})
}

// positional expands $@ and $*: one field per parameter, except "$*",
// which joins them with the first byte of IFS.
func (e *expander) positional(name string) error {
	params := e.s.params
	if e.quoted && name == "*" {
		return e.add(strings.Join(params, firstByte(e.s.ifs())), true, false)
	}
	for i, p := range params {
		if i > 0 {
			e.breakField()
		}
		if err := e.add(p, e.quoted, !e.quoted); err != nil {
			return err
		}
	}
	return nil
}

// unbound reports an unset parameter under set -u and ends the script.
func (e *expander) unbound(name string) error {
	e.s.errorf("%s: unbound variable", name)
	return e.s.fatal(1)
}

// checkSet enforces set -u for a parameter read as a value; $@ and $* are
// exempt, as POSIX now says.
func (e *expander) checkSet(r paramRef) error {
	if !r.set && e.s.opts[optNounset] && r.exp.Name != "@" && r.exp.Name != "*" {
		return e.unbound(r.exp.Name)
	}
	return nil
}

// useWord reports whether ${x-w} and its kin take the word: x unset, or,
// with the colon, empty.
func useWord(r paramRef) bool { return !r.set || r.exp.Colon && r.value == "" }

type (
	plainParam     struct{}
	lengthParam    struct{}
	defaultParam   struct{}
	assignParam    struct{}
	alternateParam struct{}
	errorParam     struct{}
	trimParam      struct{ suffix, long bool }
	badParam       struct{}
)

// expand of a ${…} this shell does not have fails the command, as bash
// fails it, when it is reached.
func (badParam) expand(e *expander, r paramRef) error {
	e.s.errorf("${%s}: bad substitution", r.exp.Name)
	return e.s.fatal(1)
}

// expand of $x is its value.
func (plainParam) expand(e *expander, r paramRef) error {
	if err := e.checkSet(r); err != nil {
		return err
	}
	return e.addValue(r.value)
}

// expand of ${#x} is the value's length in bytes; ${#@} counts parameters.
func (lengthParam) expand(e *expander, r paramRef) error {
	if r.exp.Name == "@" || r.exp.Name == "*" {
		return e.addValue(strconv.Itoa(len(e.s.params)))
	}
	if err := e.checkSet(r); err != nil {
		return err
	}
	return e.addValue(strconv.Itoa(len(r.value)))
}

// expand of ${x-w} is w when x is unset (or empty, with the colon).
func (defaultParam) expand(e *expander, r paramRef) error {
	if useWord(r) {
		return e.expandArg(r.exp.Arg)
	}
	return e.addValue(r.value)
}

// expand of ${x=w} assigns w first when ${x-w} would take it.
func (assignParam) expand(e *expander, r paramRef) error {
	if !useWord(r) {
		return e.addValue(r.value)
	}
	v, err := e.s.expandString(r.exp.Arg)
	if err != nil {
		return err
	}
	if !isName(r.exp.Name) {
		e.s.errorf("$%s: cannot assign in this way", r.exp.Name)
		return errCommandFailed
	}
	if err := e.s.setVar(r.exp.Name, v); err != nil {
		e.s.errorf(msgNamed, r.exp.Name, err)
		return e.s.fatal(1)
	}
	return e.addValue(v)
}

// expand of ${x+w} is w when x is set (and not empty, with the colon).
func (alternateParam) expand(e *expander, r paramRef) error {
	if useWord(r) {
		return nil
	}
	return e.expandArg(r.exp.Arg)
}

// expand of ${x?w} fails the script with w as the message when ${x-w}
// would take the word.
func (errorParam) expand(e *expander, r paramRef) error {
	if !useWord(r) {
		return e.addValue(r.value)
	}
	msg, err := e.s.expandString(r.exp.Arg)
	if err != nil {
		return err
	}
	if msg == "" {
		msg = "parameter not set"
		if r.exp.Colon {
			msg = "parameter null or not set"
		}
	}
	e.s.errorf(msgNamed, r.exp.Name, msg)
	return e.s.fatal(1)
}

// expand of ${x#p} and its kin removes the shortest (or longest) prefix
// (or suffix) matching p.
func (t trimParam) expand(e *expander, r paramRef) error {
	if err := e.checkSet(r); err != nil {
		return err
	}
	pat, err := e.s.expandPattern(r.exp.Arg)
	if err != nil {
		return err
	}
	if t.suffix {
		return e.addValue(trimSuffix(r.value, pat, t.long))
	}
	return e.addValue(trimPrefix(r.value, pat, t.long))
}

// paramValue is a parameter's value and whether it is set: a special
// parameter, a positional one, or a variable.
func (s *Shell) paramValue(name string) (string, bool) {
	if sp, ok := specialParamTable[name]; ok {
		return sp.value(s)
	}
	if isAllDigits(name) {
		n, err := strconv.Atoi(name)
		if err != nil || n > len(s.params) {
			return "", false
		}
		if n == 0 {
			return s.arg0, true
		}
		return s.params[n-1], true
	}
	return s.vars.get(name)
}
