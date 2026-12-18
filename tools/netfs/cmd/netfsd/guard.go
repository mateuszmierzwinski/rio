package main

import (
	"errors"
	"fmt"
	"net"
	"net/netip"
	"strings"
	"time"
)

// allowlist is the addresses a connection may come from. The protocol has
// no authentication, so this is what keeps the rest of the LAN out. Empty
// means anyone (said loudly at start-up).
type allowlist []netip.Prefix

// parseAllow reads "a.b.c.d[/n],..." into an allowlist.
func parseAllow(spec string) (allowlist, error) {
	var out allowlist
	for _, part := range strings.Split(spec, ",") {
		part = strings.TrimSpace(part)
		if part == "" {
			continue
		}
		if !strings.Contains(part, "/") {
			part += "/32"
		}
		p, err := netip.ParsePrefix(part)
		if err != nil {
			return nil, fmt.Errorf("-allow %q: %w", part, err)
		}
		out = append(out, p.Masked())
	}
	return out, nil
}

// permits says whether addr may connect.
func (a allowlist) permits(addr net.Addr) bool {
	if len(a) == 0 {
		return true
	}
	tcp, ok := addr.(*net.TCPAddr)
	if !ok {
		return false
	}
	ip, ok := netip.AddrFromSlice(tcp.IP)
	if !ok {
		return false
	}
	ip = ip.Unmap()
	for _, p := range a {
		if p.Contains(ip) {
			return true
		}
	}
	return false
}

// guardedListener refuses connections from outside the allowlist and
// holds at most `slots` open at once, so idle or slow clients cannot use
// up the process's descriptors. Accept errors back off instead of spinning.
type guardedListener struct {
	net.Listener
	allow allowlist
	slots chan struct{} // buffered to the connection limit: one token per open connection
}

func guard(l net.Listener, allow allowlist, max int) *guardedListener {
	return &guardedListener{Listener: l, allow: allow, slots: make(chan struct{}, max)}
}

// Accept returns the next permitted connection, waiting for a free slot.
func (g *guardedListener) Accept() (net.Conn, error) {
	backoff := 5 * time.Millisecond
	for {
		g.slots <- struct{}{}
		c, err := g.Listener.Accept()
		if err != nil {
			<-g.slots
			if errors.Is(err, net.ErrClosed) {
				return nil, err
			}
			time.Sleep(backoff) // EMFILE and friends: wait rather than spin
			backoff = min(backoff*2, time.Second)
			continue
		}
		if !g.allow.permits(c.RemoteAddr()) {
			<-g.slots
			_ = c.Close() // refused before a byte was read: nothing to report
			continue
		}
		return &slotConn{Conn: c, release: func() { <-g.slots }}, nil
	}
}

// slotConn gives its slot back when closed, once.
type slotConn struct {
	net.Conn
	release func()
	closed  bool
}

func (c *slotConn) Close() error {
	if !c.closed {
		c.closed = true
		c.release()
	}
	return c.Conn.Close()
}
