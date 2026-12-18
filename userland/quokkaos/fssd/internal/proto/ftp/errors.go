package ftp

import "errors"

// The package's own errors. None is ever sent to a client as text: replies
// come from the fixed table in output.go.
var (
	errLineTooLong   = errors.New("ftp: command line too long")
	errSyntax        = errors.New("ftp: malformed command")
	errBadAddress    = errors.New("ftp: malformed data address")
	errBounce        = errors.New("ftp: data address is not the client")
	errNoPassivePort = errors.New("ftp: no passive port free")
	errBadOffset     = errors.New("ftp: restart offset past the end")
	errAcrossShares  = errors.New("ftp: rename across shares")
	errVirtualRoot   = errors.New("ftp: the root holds only shares")
	errDataOpen      = errors.New("ftp: data connection failed")
	// errLocal marks a transfer failure on the file's side (disk full, read
	// error) as opposed to the network's.
	errLocal = errors.New("ftp: local side")
)
