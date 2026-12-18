// Package netos is nettools' ports over the running kernel: netlink dumps
// and /proc/net for System, a ping socket for Pinger, the wall clock for
// Clock.
package netos

import (
	"context"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

// errUnknownTable is a /proc/net table name that is not one of the four.
var errUnknownTable = errors.New("unknown socket table")

// tables are the /proc/net socket tables Sockets reads; nothing else is
// opened, whatever the caller passes.
var tables = map[string]bool{"tcp": true, "tcp6": true, "udp": true, "udp6": true}

// system reads the kernel's view: /proc/net's tables under root, the
// processes under proc.
type system struct{ root, proc string }

// NewSystem is the System of the running kernel.
func NewSystem() nettools.System { return system{root: "/proc/net", proc: "/proc"} }

func (s system) Links() ([]netinfo.Link, error) {
	msgs, err := dump(syscall.RTM_GETLINK, syscall.AF_UNSPEC)
	return netinfo.ParseLinks(msgs), err
}

func (s system) Addrs() ([]netinfo.Addr, error) {
	msgs, err := dump(syscall.RTM_GETADDR, syscall.AF_UNSPEC)
	return netinfo.ParseAddrs(msgs), err
}

func (s system) Routes() ([]netinfo.Route, error) {
	msgs, err := dump(syscall.RTM_GETROUTE, syscall.AF_INET)
	return netinfo.ParseRoutes(msgs), err
}

func (s system) DevStats() (map[string]netinfo.DevStats, error) {
	data, err := os.ReadFile(filepath.Join(s.root, "dev"))
	if err != nil {
		return nil, err
	}
	return netinfo.ParseDev(data)
}

func (s system) Arp() ([]netinfo.ArpEntry, error) {
	data, err := os.ReadFile(filepath.Join(s.root, "arp"))
	if err != nil {
		return nil, err
	}
	return netinfo.ParseArp(data)
}

func (s system) Sockets(proto string) ([]netinfo.Socket, error) {
	if !tables[proto] {
		return nil, fmt.Errorf("%w: %q", errUnknownTable, proto)
	}
	data, err := os.ReadFile(filepath.Join(s.root, proto)) // #nosec G304 -- one of four fixed names
	if os.IsNotExist(err) {
		return nil, nil // a kernel without IPv6 has no tcp6
	}
	if err != nil {
		return nil, err
	}
	return netinfo.ParseSockets(data, proto)
}

// dump is one netlink route-family dump, parsed into messages.
func dump(request, family int) ([]syscall.NetlinkMessage, error) {
	raw, err := syscall.NetlinkRIB(request, family)
	if err != nil {
		return nil, fmt.Errorf("netlink: %w", err)
	}
	return syscall.ParseNetlinkMessage(raw)
}

// realClock is the wall clock.
type realClock struct{}

// NewClock is the real Clock.
func NewClock() nettools.Clock { return realClock{} }

func (realClock) Now() time.Time { return time.Now() }

// Sleep waits d or until ctx ends.
func (realClock) Sleep(ctx context.Context, d time.Duration) {
	if d <= 0 {
		return
	}
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-t.C:
	case <-ctx.Done():
	}
}
