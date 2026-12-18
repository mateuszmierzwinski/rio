// Package grep is QuokkaOS's grep, with egrep (grep -E) and fgrep
// (grep -F): GNU grep's options, output and exit status, over the
// multi-call binary's Env. Patterns compile through internal/posixre into
// Go's RE2 engine, so matching is linear in the input whatever the
// pattern, and back-references are refused rather than mismatched.
package grep

import (
	"bufio"
	"context"
	"errors"
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// Tools is grep, egrep and fgrep, by the name each is run as.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"grep":  grepTool{mode: modeBasic},
		"egrep": grepTool{mode: modeExtended},
		"fgrep": grepTool{mode: modeFixed},
	}
}

// Run searches the operands (standard input when there are none, the
// working directory under -r) for the patterns: status 0 when a line was
// selected, 1 when none was, 2 on an error unless -q matched.
func (t grepTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseArgs(env, args, t.mode)
	if err != nil {
		return reportSetupError(env, err)
	}
	patterns, operands, err := gatherPatterns(env, o, operands)
	if err != nil {
		return reportSetupError(env, err)
	}
	m, err := newMatcher(patterns, o)
	if err != nil {
		return reportSetupError(env, err)
	}
	s := newSession(ctx, env, o, m)
	s.searchAll(operands)
	return s.status()
}

// gatherPatterns is every pattern: each -e split at its newlines, each -f
// file's lines, or else the first operand (which is then no file).
func gatherPatterns(env *coreutils.Env, o *options, operands []string) ([]string, []string, error) {
	var patterns []string
	for _, p := range o.patterns {
		patterns = append(patterns, splitPatterns(p)...)
	}
	for _, f := range o.patternFiles {
		lines, err := readPatternFile(env, f)
		if err != nil {
			return nil, nil, err
		}
		patterns = append(patterns, lines...)
	}
	if len(o.patterns) > 0 || len(o.patternFiles) > 0 {
		return patterns, operands, nil
	}
	if len(operands) == 0 {
		return nil, nil, errNoPattern
	}
	return splitPatterns(operands[0]), operands[1:], nil
}

// readPatternFile is a -f file's patterns ("-" is standard input).
func readPatternFile(env *coreutils.Env, name string) ([]string, error) {
	var data []byte
	var err error
	if name == coreutils.Stdin {
		data, err = io.ReadAll(env.Stdin)
	} else {
		data, err = coreutils.ReadFile(env, name)
	}
	if err != nil {
		return nil, fmt.Errorf("%s: %s", coreutils.Quote(name), coreutils.ErrText(err))
	}
	return patternFileLines(string(data)), nil
}

// newSession is a run over env, not yet started.
func newSession(ctx context.Context, env *coreutils.Env, o *options, m lineMatcher) *session {
	s := &session{ctx: ctx, env: env, o: o, m: m, out: bufio.NewWriter(env.Stdout), eol: '\n',
		ancestors: map[dirID]bool{}}
	if o.nullData {
		s.eol = 0
	}
	return s
}

// reportSetupError prints why grep could not start, unless the flag
// package already has, and returns status 2.
func reportSetupError(env *coreutils.Env, err error) int {
	switch {
	case errors.Is(err, getopt.ErrUsage):
	case errors.Is(err, errNoPattern):
		writeUsageHint(env.Stderr)
	default:
		_ = coreutils.Report(env, "grep", err)
	}
	return 2
}

// status is the exit status, once the output is flushed: a failed write
// is an error like any other.
func (s *session) status() int {
	if err := s.out.Flush(); err != nil {
		_ = coreutils.Report(s.env, "grep", fmt.Errorf("write error: %s", coreutils.ErrText(err)))
		return 2
	}
	switch {
	case s.failed && (!s.o.quiet || !s.selected):
		return 2
	case s.selected:
		return 0
	}
	return 1
}
