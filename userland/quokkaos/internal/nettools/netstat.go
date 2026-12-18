package nettools

import (
	"context"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// netstatTool shows sockets, the routing table (-r) or the interface
// table (-i), as net-tools' netstat does.
type netstatTool struct{ sys System }

func (t netstatTool) Run(_ context.Context, args []string, out, errOut io.Writer) int {
	o, err := parseNetstatArgs(args, errOut)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	switch {
	case o.routes:
		return showRoutes(t.sys, o.numeric, out, errOut, "netstat")
	case o.interfaces:
		return t.showInterfaces(out, errOut)
	}
	return t.showSockets(o, out, errOut)
}

// parseNetstatArgs reads netstat's options: -t -u -l -a -n -p -r -i (and
// -e -W -v, accepted and ignored, as scripts pass them).
func parseNetstatArgs(args []string, errOut io.Writer) (netstatOptions, error) {
	var o netstatOptions
	fs := getopt.NewFlagSet("netstat", "netstat [-tulanp] | -r | -i", errOut)
	fs.BoolVar(&o.tcp, "t", false, "TCP sockets")
	fs.BoolVar(&o.udp, "u", false, "UDP sockets")
	fs.BoolVar(&o.listening, "l", false, "only listening sockets (servers)")
	fs.BoolVar(&o.all, "a", false, "listening and connected sockets")
	fs.BoolVar(&o.numeric, "n", false, "numbers, not names (always, for sockets)")
	fs.BoolVar(&o.programs, "p", false, "the PID/Program name column (- for a socket the kernel holds itself)")
	fs.BoolVar(&o.routes, "r", false, "the routing table")
	fs.BoolVar(&o.interfaces, "i", false, "the interface table")
	for _, ignored := range []string{"e", "W", "v"} {
		_ = fs.Bool(ignored, false, "accepted and ignored")
	}
	operands, err := getopt.Parse(fs, args, "tulanpriewWv", "")
	if err == nil && len(operands) > 0 {
		fs.Usage()
		err = getopt.ErrUsage
	}
	if !o.tcp && !o.udp {
		o.tcp, o.udp = true, true
	}
	return o, err
}

// showSockets prints the selected tables' sockets.
func (t netstatTool) showSockets(o netstatOptions, out, errOut io.Writer) int {
	var socks []netinfo.Socket
	for _, proto := range protocolsOf(o) {
		s, err := t.sys.Sockets(proto)
		if err != nil {
			return report(errOut, "netstat", err)
		}
		socks = append(socks, s...)
	}
	writeSocketTable(out, selectSockets(socks, o), o, t.ownersFor(o))
	return 0
}

// ownersFor is who holds the sockets, when -p asks; nil otherwise. Not
// knowing is not an error: netstat shows "-" for what it cannot attribute.
func (t netstatTool) ownersFor(o netstatOptions) map[uint64]netinfo.Process {
	if !o.programs {
		return nil
	}
	owners, err := t.sys.SocketOwners()
	if err != nil {
		return nil
	}
	return owners
}

// protocolsOf is the /proc/net tables netstat reads for o.
func protocolsOf(o netstatOptions) []string {
	var protos []string
	if o.tcp {
		protos = append(protos, "tcp", "tcp6")
	}
	if o.udp {
		protos = append(protos, "udp", "udp6")
	}
	return protos
}

// selectSockets keeps the servers (-l), everything (-a), or by default
// everything but the servers.
func selectSockets(socks []netinfo.Socket, o netstatOptions) []netinfo.Socket {
	var keep []netinfo.Socket
	for _, s := range socks {
		server := isServer(s)
		if o.all || server == o.listening {
			keep = append(keep, s)
		}
	}
	return keep
}

// isServer is whether a socket waits for others: a TCP listener, or an
// unconnected UDP socket, as netstat counts them.
func isServer(s netinfo.Socket) bool {
	if strings.HasPrefix(s.Proto, "udp") {
		return s.State == ""
	}
	return s.State == "LISTEN"
}

// showInterfaces prints netstat -i's table.
func (t netstatTool) showInterfaces(out, errOut io.Writer) int {
	ifaces, err := gatherInterfaces(t.sys)
	if err != nil {
		return report(errOut, "netstat", err)
	}
	writeInterfaceTable(out, ifaces)
	return 0
}
