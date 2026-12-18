package sysinfo

import (
	"fmt"
	"io"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// emit writes text to standard output; a failed write is reported as
// "name: write error" and gives status 1.
func emit(env *coreutils.Env, name, text string) int {
	if _, err := io.WriteString(env.Stdout, text); err != nil {
		return coreutils.Report(env, name, fmt.Errorf("write error: %s", coreutils.ErrText(err)))
	}
	return 0
}

// usageFail reports a misuse as GNU does — the message, then where to
// find help — and returns status.
func usageFail(env *coreutils.Env, name, msg string, status int) int {
	_, _ = fmt.Fprintf(env.Stderr, "%s: %s\nTry '%s --help' for more information.\n", name, msg, name)
	return status
}

// extraOperand reports the first operand a command does not take: status 1.
func extraOperand(env *coreutils.Env, name, operand string) int {
	return usageFail(env, name, "extra operand "+coreutils.QuoteAlways(operand), 1)
}

// missingOperand reports a command given too few operands: status 1.
func missingOperand(env *coreutils.Env, name string) int {
	return usageFail(env, name, "missing operand", 1)
}

// signalListing is kill -l's list (one name a line) or -L's table of sigs.
func signalListing(sigs []signalInfo, table bool) string {
	var b strings.Builder
	width := signalNameWidth(sigs)
	for _, s := range sigs {
		b.WriteString(signalLine(s, table, width))
	}
	return b.String()
}

// signalLine is one signal as -l lists it (its name) or -L tabulates it
// (number, name padded to width, description), as GNU's kill prints them.
func signalLine(s signalInfo, table bool, width int) string {
	if table {
		return fmt.Sprintf("%2d %-*s %s\n", s.num, width, s.name, s.desc)
	}
	return s.name + "\n"
}

// translateSignal is kill -l OPERAND: a number's name (an exit status
// above 128 read as the signal that caused it), or a name's number; with
// table, the signal's table line either way.
func translateSignal(op string, table bool) (string, error) {
	if n, err := strconv.Atoi(op); err == nil {
		if n > 128 {
			n -= 128
		}
		s, ok := signalByNumber(n)
		if !ok {
			return "", errInvalidSignal
		}
		return signalLine(s, table, signalNameWidth(allSignals())), nil
	}
	n, err := parseSignal(op)
	if err != nil {
		return "", err
	}
	if s, ok := signalByNumber(n); ok && table {
		return signalLine(s, true, signalNameWidth(allSignals())), nil
	}
	return strconv.Itoa(n) + "\n", nil
}

// factorLine is factor's line for n: "n: p p q", or with exponents
// "n: p^2 q".
func factorLine(n uint64, factors []uint64, exponents bool) string {
	var b strings.Builder
	b.WriteString(strconv.FormatUint(n, 10) + ":")
	for i := 0; i < len(factors); {
		j := i
		for j < len(factors) && factors[j] == factors[i] {
			j++
		}
		b.WriteString(factorTerm(factors[i], j-i, exponents))
		i = j
	}
	return b.String() + "\n"
}

// factorTerm is one prime taken count times: " p^count" with exponents
// (" p" for once), the prime repeated otherwise.
func factorTerm(p uint64, count int, exponents bool) string {
	s := " " + strconv.FormatUint(p, 10)
	switch {
	case !exponents:
		return strings.Repeat(s, count)
	case count > 1:
		return s + "^" + strconv.Itoa(count)
	}
	return s
}
