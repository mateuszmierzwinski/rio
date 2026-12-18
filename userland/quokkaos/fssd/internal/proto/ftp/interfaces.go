// Package ftp is fssd's own FTP server (RFC 959, 2389, 3659, 2428): passive
// and extended-passive data connections, resumable transfers, machine
// listings, and a virtual filesystem whose root lists the shares a caller may
// use over FTP. Everything a caller touches goes through the core contracts —
// auth.Authenticator to sign in, shares.Directory for the shares, fsys.Tree
// for their files — so this package never names a path on the disk.
//
// TYPE A is accepted but files are always sent as stored (binary): converting
// line endings would make SIZE, REST and resume lie, and every client in use
// today asks for TYPE I before a transfer anyway.
package ftp

import (
	"context"
	"io"
	"net"
)

// Server is one FTP service. Serve answers connections from ln until ctx
// ends, then closes ln and every connection it opened and returns once the
// goroutines it started have finished.
type Server interface {
	Serve(ctx context.Context, ln net.Listener) error
}

// commandHandler carries out one FTP command for a session. The control
// goroutine calls it; a handler that starts a transfer hands the bytes to the
// session's transfer goroutine and returns at once.
type commandHandler interface {
	handle(s *session, arg string)
}

// dataOpener is the data connection a PASV, EPSV, PORT or EPRT prepared: open
// produces it (accepting or dialling), close releases whatever was reserved.
// close may be called more than once and from another goroutine (ABOR).
type dataOpener interface {
	open(ctx context.Context) (net.Conn, error)
	close()
}

// dataJob is what one transfer does with its data connection: transfer moves
// the bytes (local-side failures wrapped with errLocal), finish commits the
// result when ok or throws it away otherwise.
type dataJob interface {
	transfer(conn io.ReadWriter) error
	finish(ok bool) error
}
