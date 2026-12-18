package shell

import (
	"errors"
	"io"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/printfmt"
)

type echoCmd struct{}

func (echoCmd) Help() string {
	return "echo [-neE] words…  print words (-n: no newline, -e: escapes)"
}

// Run prints its words as bash's echo does: escapes only with -e.
func (echoCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	return s.writeOut(out, "echo", printfmt.Echo(args[1:]))
}

// writeOut writes a built-in's output; a failed write is an error, as when
// the output is closed.
func (s *Shell) writeOut(out io.Writer, name, text string) int {
	if _, err := io.WriteString(out, text); err != nil {
		if errors.Is(err, syscall.EPIPE) {
			return 1 // the reader is gone; the pipeline element ends quietly, as on SIGPIPE
		}
		s.errorf("%s: write error: %s", name, errText(err))
		return 1
	}
	return 0
}

type printfCmd struct{}

func (printfCmd) Help() string { return "printf format [args…]  formatted output" }
func (printfCmd) Run(s *Shell, args []string, out, _ io.Writer) int {
	if len(args) > 1 && args[1] == "--" {
		args = args[1:]
	}
	if len(args) < 2 {
		s.errorf("printf: usage: printf format [arguments]")
		return 2
	}
	text, errs, _ := printfmt.Format(args[1], args[2:])
	status := s.writeOut(out, "printf", text)
	for _, e := range errs {
		s.errorf("printf: %s", e)
		status = 1
	}
	return status
}

type readCmd struct{}

func (readCmd) Help() string { return "read [-r] [-p prompt] [name…]  read a line into variables" }

// Run reads one line from standard input and splits it on IFS into the
// names; the last takes the rest of the line. Without -r a backslash quotes
// the next character and joins lines. Status 1 at end of input.
func (readCmd) Run(s *Shell, args []string, _, errOut io.Writer) int {
	raw, prompt, names := readFlags(args[1:])
	if prompt != "" && s.interactive {
		_, _ = io.WriteString(errOut, prompt)
	}
	line, eof := readInputLine(s.stdin(), raw, s.limits.MaxValue)
	status := 0
	if eof {
		status = 1
	}
	if len(names) == 0 {
		return max(status, s.assignRead("REPLY", plainText(line)))
	}
	for i, value := range splitRead(line, s.ifs(), len(names)) {
		status = max(status, s.assignRead(names[i], value))
	}
	return status
}

// readFlags takes -r and -p prompt off read's arguments.
func readFlags(args []string) (bool, string, []string) {
	raw, prompt := false, ""
	for len(args) > 0 && strings.HasPrefix(args[0], "-") && len(args[0]) > 1 {
		switch {
		case args[0] == "-r":
			raw = true
		case args[0] == "-p" && len(args) > 1:
			prompt, args = args[1], args[1:]
		case args[0] == "--":
			return raw, prompt, args[1:]
		}
		args = args[1:]
	}
	return raw, prompt, args
}

// assignRead sets one variable read assigns; 1 when it cannot.
func (s *Shell) assignRead(name, value string) int {
	if !isName(name) {
		s.errorf("read: `%s': %s", name, errNotIdentifier)
		return 1
	}
	if err := s.setVar(name, value); err != nil {
		s.errorf(msgNamed, name, err)
		return 1
	}
	return 0
}

// readInputLine reads one line a byte at a time — never past its newline,
// so what follows stays for the next reader — up to max bytes. Without raw
// a backslash quotes the next byte and a backslash-newline joins lines.
func readInputLine(r io.Reader, raw bool, limit int) ([]readChar, bool) {
	var line []readChar
	escaped := false
	for len(line) < limit {
		c, ok := readByte(r)
		switch {
		case !ok:
			return line, true
		case escaped:
			escaped = false
			if c != '\n' {
				line = append(line, readChar{c: c, escaped: true})
			}
		case c == '\\' && !raw:
			escaped = true
		case c == '\n':
			return line, false
		default:
			line = append(line, readChar{c: c})
		}
	}
	return line, false
}

// readByte reads one byte; false at the end of input or on an error.
func readByte(r io.Reader) (byte, bool) {
	var b [1]byte
	for range 100 { // a reader returning (0, nil) forever must not hang the shell
		n, err := r.Read(b[:])
		if n == 1 {
			return b[0], true
		}
		if err != nil {
			return 0, false
		}
	}
	return 0, false
}
