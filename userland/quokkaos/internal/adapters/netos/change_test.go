package netos

import (
	"errors"
	"net/netip"
	"os"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// A change asked of the real kernel by a process that may not make it is
// refused with EPERM, and the refusal is matched to its request. (Run as
// root, as on the board, the change would be made: see the board test.)
func TestAChangeWithoutTheRightIsRefused(t *testing.T) {
	if os.Geteuid() == 0 {
		t.Skip("running as root: the change would be made")
	}
	r := netinfo.Route{Dst: netip.MustParsePrefix("10.250.0.0/16"), Gateway: netip.MustParseAddr("127.0.0.1")}
	err := NewChanger().AddRoute(r)
	if !errors.Is(err, syscall.EPERM) {
		t.Fatalf("got %v, want EPERM", err)
	}
}

// On the board (root, minikern), a route to a prefix nothing uses is added,
// read back from the routing table and deleted. Opt-in: it changes the
// machine's routing for a moment.
func TestARouteIsAddedAndDeletedOnTheBoard(t *testing.T) {
	if os.Getenv("NETOS_CHANGE") != "1" {
		t.Skip("set NETOS_CHANGE=1 to change this machine's routes")
	}
	sys, ch := NewSystem(), NewChanger()
	addrs, err := sys.Addrs()
	if err != nil {
		t.Fatal(err)
	}
	gw := firstIPv4Neighbour(t, addrs)
	r := netinfo.Route{Dst: netip.MustParsePrefix("10.250.0.0/16"), Gateway: gw}
	if err := ch.AddRoute(r); err != nil {
		t.Fatalf("add: %v", err)
	}
	if !hasRoute(t, sys.(system), r) {
		t.Fatal("the route was not in the table")
	}
	if err := ch.AddRoute(r); !errors.Is(err, syscall.EEXIST) {
		t.Errorf("adding it twice: %v", err)
	}
	if err := ch.DelRoute(r); err != nil || hasRoute(t, sys.(system), r) {
		t.Fatalf("del: %v", err)
	}
	if err := ch.DelRoute(r); !errors.Is(err, syscall.ESRCH) {
		t.Errorf("deleting it twice: %v", err)
	}
}

// firstIPv4Neighbour is an address on the first non-loopback IPv4 subnet,
// one above the network's: a gateway the kernel will accept.
func firstIPv4Neighbour(t *testing.T, addrs []netinfo.Addr) netip.Addr {
	t.Helper()
	for _, a := range addrs {
		if a.Prefix.Addr().Is4() && !a.Prefix.Addr().IsLoopback() {
			return a.Prefix.Masked().Addr().Next()
		}
	}
	t.Skip("no IPv4 address here")
	return netip.Addr{}
}

// hasRoute is whether the routing table holds r's destination via its gateway.
func hasRoute(t *testing.T, s system, r netinfo.Route) bool {
	t.Helper()
	routes, err := s.Routes()
	if err != nil {
		t.Fatal(err)
	}
	for _, got := range routes {
		if got.Dst == r.Dst && got.Gateway == r.Gateway {
			return true
		}
	}
	return false
}
