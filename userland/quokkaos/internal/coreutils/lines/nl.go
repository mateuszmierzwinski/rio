package lines

import (
	"context"
	"fmt"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/posixre"
)

const (
	nlUsage = "nl [-b a|t|n|pBRE] [-n ln|rn|rz] [-w N] [-s SEP] [-v N] [-i N] [file]..."
	// nlMaxWidth bounds -w: a number field wider than this is a mistake,
	// and one per line would let an option exhaust memory.
	nlMaxWidth = 1 << 16
)

// nlFormats are -n's formats, in Go's printf syntax with the width as an
// argument.
var nlFormats = map[string]string{"ln": "%-*d", "rn": "%*d", "rz": "%0*d"}

// nlTool writes its inputs with line numbers, numbering on across files.
type nlTool struct{}

// Run is nl.
func (nlTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "nl")
	o, files, err := parseNlArgs(env, args)
	if err != nil {
		return s.argStatus(err)
	}
	n := o.start
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		return coreutils.EachLine(r, func(line string, _ bool) error {
			_, _ = s.out.WriteString(o.prefix(line, &n))
			_, _ = s.out.WriteString(line)
			_ = s.out.WriteByte('\n')
			return writeErr(s.out)
		})
	}))
}

// parseNlArgs reads nl's options.
func parseNlArgs(env *coreutils.Env, args []string) (nlOptions, []string, error) {
	fs := getopt.NewFlagSet("nl", nlUsage, env.Stderr)
	var style, format string
	var width int64
	var o nlOptions
	stringFlag(fs, &style, "b", "body-numbering", "t", "which lines to number: a, t, n or pBRE")
	stringFlag(fs, &format, "n", "number-format", "rn", "number format: ln, rn or rz")
	int64Flag(fs, &width, "w", "number-width", 6, "columns for line numbers")
	stringFlag(fs, &o.separator, "s", "number-separator", "\t", "text after each number")
	int64Flag(fs, &o.start, "v", "starting-line-number", 1, "the first line number")
	int64Flag(fs, &o.incr, "i", "line-increment", 1, "the step between line numbers")
	files, err := getopt.Parse(fs, args, "", "bnwsvi")
	if err != nil {
		return nlOptions{}, nil, err
	}
	return o, files, o.resolve(style, format, width)
}

// resolve checks and stores the style, format and width.
func (o *nlOptions) resolve(style, format string, width int64) error {
	if width < 1 || width > nlMaxWidth {
		return invalidValueError{what: "invalid line number field width", value: fmt.Sprint(width), class: ErrInvalidCount}
	}
	o.width = int(width)
	var ok bool
	if o.format, ok = nlFormats[format]; !ok {
		return invalidValueError{what: "invalid line numbering format", value: format, class: ErrInvalidFormat}
	}
	var err error
	o.selector, err = parseBodyStyle(style)
	return err
}

// parseBodyStyle is -b's selector: a (all), t (non-empty), n (none) or
// pBRE (lines matching the basic regular expression).
func parseBodyStyle(style string) (lineSelector, error) {
	switch {
	case style == "a":
		return allLines{}, nil
	case style == "t":
		return nonEmptyLines{}, nil
	case style == "n":
		return noLines{}, nil
	case strings.HasPrefix(style, "p"):
		re, err := posixre.Compile(style[1:], posixre.Options{})
		if err != nil {
			return nil, fmt.Errorf("%s: %w", coreutils.QuoteAlways(style[1:]), err)
		}
		return matchingLines{re: re}, nil
	}
	return nil, invalidValueError{what: "invalid body numbering style", value: style, class: ErrInvalidStyle}
}

// prefix is what goes before line: its number and the separator when it is
// numbered (advancing *n), otherwise as many spaces.
func (o nlOptions) prefix(line string, n *int64) string {
	if !o.selector.selects(line) {
		return strings.Repeat(" ", o.width+len(o.separator))
	}
	p := fmt.Sprintf(o.format, o.width, *n) + o.separator
	*n += o.incr
	return p
}

// selects is every line.
func (allLines) selects(string) bool { return true }

// selects is a line with any text.
func (nonEmptyLines) selects(line string) bool { return line != "" }

// selects is no line.
func (noLines) selects(string) bool { return false }

// selects is a line the expression matches.
func (m matchingLines) selects(line string) bool { return m.re.MatchString(line) }
