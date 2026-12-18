// Package bridge is the regress.Power port over the Purple TestBed Bridge:
// its control port switches the relay on the board's power brick
// (kernel/docs/WIFI_BRIDGE.md; kernel/test/hil/board.py bridge_rail).
package bridge

import (
	"bufio"
	"context"
	"errors"
	"net"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

// Relay timing: how long the power stays off, and the bound of one command.
const (
	offTime        = 4 * time.Second
	commandTimeout = 5 * time.Second
)

// power is the regress.Power over the bridge's control port at addr.
type power struct {
	addr string
}

// New returns the Power for the bridge at addr (host:port, e.g. :4242).
func New(addr string) regress.Power { return &power{addr: addr} }

// Cycle sets the rail HIGH (the relay cuts the power), waits offTime and sets
// it LOW (power restored). The rail is left LOW if waiting is cancelled.
func (p *power) Cycle(ctx context.Context) error {
	if err := p.setRail(ctx, "HIGH"); err != nil {
		return err
	}
	t := time.NewTimer(offTime)
	defer t.Stop()
	select {
	case <-t.C:
	case <-ctx.Done():
	}
	return p.setRail(context.WithoutCancel(ctx), "LOW")
}

// setRail sends `SET RAIL <level>` and checks the `OK ... <level>` answer.
func (p *power) setRail(ctx context.Context, level string) error {
	d := net.Dialer{Timeout: commandTimeout}
	conn, err := d.DialContext(ctx, "tcp", p.addr)
	if err != nil {
		return err
	}
	defer func() { _ = conn.Close() }()
	_ = conn.SetDeadline(time.Now().Add(commandTimeout))
	if _, err := conn.Write([]byte("SET RAIL " + level + "\n")); err != nil {
		return err
	}
	reply, err := bufio.NewReader(conn).ReadString('\n')
	if err != nil {
		return err
	}
	return checkReply(reply, level)
}

// checkReply accepts `OK <pin> RAIL <level>` and nothing else.
func checkReply(reply, level string) error {
	reply = strings.TrimSpace(reply)
	if !strings.HasPrefix(reply, "OK ") || !strings.HasSuffix(reply, level) {
		return errors.Join(ErrRelay, errors.New(reply))
	}
	return nil
}
