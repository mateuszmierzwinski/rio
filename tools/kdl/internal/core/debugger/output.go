package debugger

import (
	"encoding/json"
	"fmt"
	"io"
	"strings"
)

// WriteAnswer writes a for a person: the command, its lines, and its rc when
// that is not 0.
func WriteAnswer(w io.Writer, a Answer) error {
	var b strings.Builder
	fmt.Fprintf(&b, "kdl> %s\n", a.Command)
	for _, r := range a.Records {
		b.WriteString(r.Line + "\n")
	}
	if a.RC != 0 {
		fmt.Fprintf(&b, "(rc %d)\n", a.RC)
	}
	_, err := io.WriteString(w, b.String())
	return err
}

// WriteEntry writes how the machine was stopped.
func WriteEntry(w io.Writer, e Entry) error {
	if e.AlreadyThere {
		_, err := fmt.Fprintln(w, "the board was already in the debugger")
		return err
	}
	var b strings.Builder
	fmt.Fprintf(&b, "stopped: %s\n", e.Reason)
	for _, r := range e.Records {
		b.WriteString(r.Line + "\n")
	}
	_, err := io.WriteString(w, b.String())
	return err
}

// WriteDump writes a dump for a person.
func WriteDump(w io.Writer, d Dump) error {
	if err := WriteEntry(w, d.Entry); err != nil {
		return err
	}
	for _, a := range d.Answers {
		if err := WriteAnswer(w, a); err != nil {
			return err
		}
	}
	return nil
}

// WriteJSON writes v, one of this package's models, for a program.
func WriteJSON(w io.Writer, v any) error {
	e := json.NewEncoder(w)
	e.SetIndent("", "  ")
	return e.Encode(v)
}
