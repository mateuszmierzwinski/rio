// SPDX-License-Identifier: MIT

package hubconf

import "errors"

var (
	// ErrSyntax means a line is not "key = value".
	ErrSyntax = errors.New("hubconf: a line is not \"key = value\"")
	// ErrUnknownKey means a key this version does not know; a typing mistake
	// must not silently leave a default in force.
	ErrUnknownKey = errors.New("hubconf: unknown key")
	// ErrNoHub means the file names no hub.
	ErrNoHub = errors.New("hubconf: no hub is configured (hub = http://...)")
	// ErrPath means keys, root and state must be absolute paths.
	ErrPath = errors.New("hubconf: keys, root and state must be absolute paths")
	// ErrTarget means the target is outside its grammar.
	ErrTarget = errors.New("hubconf: the target is not an architecture name")
)
