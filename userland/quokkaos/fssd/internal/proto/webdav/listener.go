package webdav

import (
	"net"
	"sync"
)

// limitListener caps open connections in total and per remote address. A
// connection past a cap is closed as soon as it is accepted, before a byte
// is read, so a flood from one address cannot starve the others.
type limitListener struct {
	net.Listener
	mu       sync.Mutex // protects total and perIP
	total    int
	perIP    map[string]int
	maxTotal int
	maxPerIP int
}

// newLimitListener wraps ln with the caps.
func newLimitListener(ln net.Listener, maxTotal, maxPerIP int) net.Listener {
	return &limitListener{Listener: ln, perIP: map[string]int{}, maxTotal: maxTotal, maxPerIP: maxPerIP}
}

// Accept returns the next connection within the caps; others are closed.
func (l *limitListener) Accept() (net.Conn, error) {
	for {
		c, err := l.Listener.Accept()
		if err != nil {
			return nil, err
		}
		host := remoteHost(c.RemoteAddr().String())
		if l.admit(host) {
			return &limitedConn{Conn: c, release: func() { l.release(host) }}, nil
		}
		_ = c.Close()
	}
}

// admit counts a connection in if both caps allow it.
func (l *limitListener) admit(host string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.total >= l.maxTotal || l.perIP[host] >= l.maxPerIP {
		return false
	}
	l.total++
	l.perIP[host]++
	return true
}

// release counts a closed connection out.
func (l *limitListener) release(host string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.total--
	if l.perIP[host]--; l.perIP[host] <= 0 {
		delete(l.perIP, host)
	}
}

// limitedConn releases its slot exactly once, however often it is closed.
type limitedConn struct {
	net.Conn
	once    sync.Once
	release func()
}

func (c *limitedConn) Close() error {
	err := c.Conn.Close()
	c.once.Do(c.release)
	return err
}
