package httpd

import "net"

// Service is the daemon's listener, as the composition root sees it.
type Service interface {
	// Serve accepts connections until the listener is closed, answering
	// one at a time. It returns nil on a deliberate Close.
	Serve() error
	// ServeOne answers one connection and closes it. Serve calls it, and
	// so does a test over net.Pipe — the whole request path is exercised
	// without a socket.
	ServeOne(conn net.Conn)
	// Close stops Serve.
	Close() error
}
