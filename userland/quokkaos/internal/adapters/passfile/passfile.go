// Package passfile is the rfb Secret over a file: the VNC password, read
// each time an authentication needs it and never kept (Rule 22).
package passfile

import (
	"bytes"
	"errors"
	"os"
)

// ErrExposed is a password file others may read: refused, as ssh refuses
// a private key with loose permissions, because the password it holds is
// then everyone's.
var ErrExposed = errors.New("passfile: readable by group or others (chmod 600)")

// File reads the password at Path.
type File struct {
	Path string
}

// Password is the file's first line, checked for owner-only permissions.
// The caller zeroes it after use.
func (f File) Password() ([]byte, error) {
	info, err := os.Stat(f.Path)
	if err != nil {
		return nil, err
	}
	if info.Mode().Perm()&0o077 != 0 {
		return nil, ErrExposed
	}
	b, err := os.ReadFile(f.Path) // #nosec G304 -- the operator's -passfile flag
	if err != nil {
		return nil, err
	}
	line, _, _ := bytes.Cut(b, []byte("\n"))
	pw := bytes.Clone(bytes.TrimRight(line, "\r"))
	clear(b)
	return pw, nil
}
