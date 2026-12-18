package s3

import (
	"net"
	"sync"
)

// limitListener bounds the connections open at once, in all and from one
// address: past either cap a new connection is closed as soon as it is
// accepted (Rule 25 DoS class).
type limitListener struct {
	net.Listener
	max   int
	perIP int
	mu    sync.Mutex // protects total and byIP
	total int
	byIP  map[string]int
}

// newLimitListener wraps ln with the two caps.
func newLimitListener(ln net.Listener, maxConns, perIP int) net.Listener {
	return &limitListener{Listener: ln, max: maxConns, perIP: perIP, byIP: map[string]int{}}
}

// Accept answers the next connection within the caps.
func (l *limitListener) Accept() (net.Conn, error) {
	for {
		c, err := l.Listener.Accept()
		if err != nil {
			return nil, err
		}
		ip := clientIP(c.RemoteAddr().String())
		if l.admit(ip) {
			return &limitConn{Conn: c, l: l, ip: ip}, nil
		}
		_ = c.Close()
	}
}

// admit counts a connection in, if both caps allow it.
func (l *limitListener) admit(ip string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.total >= l.max || l.byIP[ip] >= l.perIP {
		return false
	}
	l.total++
	l.byIP[ip]++
	return true
}

// leave counts a closed connection out.
func (l *limitListener) leave(ip string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.total--
	if l.byIP[ip]--; l.byIP[ip] <= 0 {
		delete(l.byIP, ip)
	}
}

// limitConn is an admitted connection; closing it frees its place once.
type limitConn struct {
	net.Conn
	l    *limitListener
	ip   string
	once sync.Once
}

func (c *limitConn) Close() error {
	c.once.Do(func() { c.l.leave(c.ip) })
	return c.Conn.Close()
}
