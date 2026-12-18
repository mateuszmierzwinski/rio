package nettools

import "errors"

// Errors the tools and their adapters report.
var (
	// ErrNoReply is a receive that timed out.
	ErrNoReply = errors.New("no reply")
	// errNoSuchInterface is an interface name the kernel does not have.
	errNoSuchInterface = errors.New("no such interface")
	// errNotSupported is a change this kernel cannot make (an MTU, a hardware
	// address, IPv6 addresses, metrics).
	errNotSupported = errors.New("not supported on this kernel")
	// errCannotDown is ifconfig ... down: the kernel has no down state.
	errCannotDown = errors.New("taking an interface down is not supported on this kernel")
	// errBadAddress is an IPv4 address or prefix that does not parse.
	errBadAddress = errors.New("bad address")
	// errBadNetmask is a netmask with holes, or not an IPv4 mask.
	errBadNetmask = errors.New("bad netmask")
	// errBadRoute is route add/del arguments that do not name a route.
	errBadRoute = errors.New("usage: route {add|del} {default|-net N[/len]|-host H} [netmask M] [gw G] [dev D]")
)
