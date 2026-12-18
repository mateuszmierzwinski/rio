package ftp

import (
	"context"
	"log/slog"
	"net"
	"time"
)

// passiveOpener is a PASV/EPSV listener waiting for the client's one data
// connection. Only a connection from the control connection's own address
// is taken — any other is closed and the wait goes on — so a third party
// that races to the advertised port cannot steal or inject the data
// (PASV port-stealing, CVE-1999-0351 class).
type passiveOpener struct {
	ln      *net.TCPListener
	peer    net.IP
	timeout time.Duration
	log     *slog.Logger
}

// open accepts the client's data connection within the timeout. ctx ending
// closes the listener, which ends the wait.
func (p *passiveOpener) open(ctx context.Context) (net.Conn, error) {
	stop := context.AfterFunc(ctx, func() { _ = p.ln.Close() })
	defer stop()
	if err := p.ln.SetDeadline(time.Now().Add(p.timeout)); err != nil {
		return nil, err
	}
	for {
		c, err := p.ln.AcceptTCP()
		if err != nil {
			return nil, err
		}
		if remoteIP(c.RemoteAddr()).Equal(p.peer) {
			return c, nil
		}
		p.log.Warn("ftp: data connection from a foreign address refused",
			"from", ipKey(remoteIP(c.RemoteAddr())), "client", ipKey(p.peer))
		_ = c.Close()
	}
}

// close releases the listener (safe to call again and concurrently).
func (p *passiveOpener) close() {
	_ = p.ln.Close()
}

// port is the listener's port, as advertised in 227/229.
func (p *passiveOpener) port() int {
	return p.ln.Addr().(*net.TCPAddr).Port
}

// listenPassive listens on ip at a port of lo..hi, starting at a random one
// and trying each in turn; lo 0 means any free port.
func listenPassive(ip net.IP, lo, hi int) (*net.TCPListener, error) {
	if lo == 0 {
		return net.ListenTCP("tcp", &net.TCPAddr{IP: ip})
	}
	n := hi - lo + 1
	start := randomOffset(n)
	for i := range n {
		ln, err := net.ListenTCP("tcp", &net.TCPAddr{IP: ip, Port: lo + (start+i)%n})
		if err == nil {
			return ln, nil
		}
	}
	return nil, errNoPassivePort
}

// activeOpener dials the client for PORT/EPRT, to an address already checked
// to be the client's own (checkActiveTarget).
type activeOpener struct {
	addr    string
	timeout time.Duration
}

func (a *activeOpener) open(ctx context.Context) (net.Conn, error) {
	d := net.Dialer{Timeout: a.timeout}
	return d.DialContext(ctx, "tcp", a.addr)
}

// close has nothing to release: an active connection is dialled per
// transfer and owned by the transfer that dialled it.
func (a *activeOpener) close() {
	// Nothing is held between transfers, so there is nothing to close.
}
