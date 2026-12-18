package fsys

import "errors"

// The errors a Tree answers with. Protocols map them to their own codes
// (FTP 550, HTTP 404, S3 NoSuchKey, ...); adapters wrap theirs into these so
// no protocol ever sees an operating-system error.
var (
	ErrNotFound    = errors.New("no such file or directory")
	ErrExists      = errors.New("already exists")
	ErrReadOnly    = errors.New("read-only")
	ErrInvalidName = errors.New("invalid name")
	ErrIsDir       = errors.New("is a directory")
	ErrNotDir      = errors.New("not a directory")
	ErrNotEmpty    = errors.New("directory not empty")
	ErrNoSpace     = errors.New("no space left")
	ErrIO          = errors.New("input/output error")
	// ErrBadOffset: a write or resume offset outside the file (past its end).
	ErrBadOffset = errors.New("offset outside the file")
)
