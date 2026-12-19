// Package uart is the debugger.Link over the Purple TestBed Bridge: the
// board's UART as a raw TCP stream (kernel/docs/WIFI_BRIDGE.md).
package uart

import (
	"context"
	"errors"
	"net"
	"os"
	"time"

	"mattmierzwinski.com/rio/tools/kdl/internal/core/debugger"
)

const (
	dialTimeout = 10 * time.Second
	readSize    = 64 << 10
)

type link struct {
	conn net.Conn
	buf  [readSize]byte
}

// Dial connects to the bridge's UART port at addr (host:port).
func Dial(ctx context.Context, addr string) (debugger.Link, error) {
	d := net.Dialer{Timeout: dialTimeout}
	conn, err := d.DialContext(ctx, "tcp", addr)
	if err != nil {
		return nil, err
	}
	return &link{conn: conn}, nil
}

func (l *link) Send(ctx context.Context, p []byte) error {
	if err := ctx.Err(); err != nil {
		return err
	}
	deadline, _ := ctx.Deadline() // the zero time is "none"
	if err := l.conn.SetWriteDeadline(deadline); err != nil {
		return err
	}
	_, err := l.conn.Write(p)
	return err
}

// Receive waits until ctx ends. Its cancellation cuts the read short through
// the connection's deadline, set by a callback that stop removes.
func (l *link) Receive(ctx context.Context) ([]byte, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	deadline, _ := ctx.Deadline()
	if err := l.conn.SetReadDeadline(deadline); err != nil {
		return nil, err
	}
	stop := context.AfterFunc(ctx, func() { _ = l.conn.SetReadDeadline(time.Now()) })
	defer stop()
	n, err := l.conn.Read(l.buf[:])
	if n > 0 {
		return append([]byte(nil), l.buf[:n]...), nil
	}
	if errors.Is(err, os.ErrDeadlineExceeded) {
		return nil, context.DeadlineExceeded
	}
	return nil, err
}

func (l *link) Close() error { return l.conn.Close() }
