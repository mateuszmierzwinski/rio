package nettools

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// routeTool shows the IPv4 routing table, as net-tools' route does, and
// adds or deletes a route: `route add default gw 192.168.86.1`,
// `route add -net 10.9.0.0 netmask 255.255.0.0 gw 192.168.86.9`,
// `route del -host 10.1.2.3`.
type routeTool struct {
	sys System
	ch  Changer
}

func (t routeTool) Run(_ context.Context, args []string, out, errOut io.Writer) int {
	fs := getopt.NewFlagSet("route", "route [-n] | route {add|del} {default|-net N|-host H} [netmask M] [gw G] [dev D]", errOut)
	numeric := fs.Bool("n", false, "show addresses as numbers (the default route as 0.0.0.0)")
	opts, command := splitAtCommand(args, "add", "del")
	operands, err := getopt.Parse(fs, opts, "n", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(command) > 0 || len(operands) > 0 {
		return t.change(append(operands, command...), errOut)
	}
	return showRoutes(t.sys, *numeric, out, errOut, "route")
}

// change applies route add|del.
func (t routeTool) change(words []string, errOut io.Writer) int {
	c, err := parseRouteChange(words)
	if err == nil && c.dev != "" {
		c.route.OutIndex, err = t.devIndex(c.dev)
	}
	if err != nil {
		return report(errOut, "route", err)
	}
	if c.add {
		err = t.ch.AddRoute(c.route)
	} else {
		err = t.ch.DelRoute(c.route)
	}
	if err != nil {
		return report(errOut, "route", err)
	}
	return 0
}

// devIndex is the index of the interface dev names.
func (t routeTool) devIndex(name string) (int, error) {
	links, err := t.sys.Links()
	if err != nil {
		return 0, err
	}
	return indexOf(links, name)
}

// showRoutes prints the routing table: route's output, and netstat -r's.
func showRoutes(sys System, numeric bool, out, errOut io.Writer, name string) int {
	routes, err := sys.Routes()
	if err != nil {
		return report(errOut, name, err)
	}
	writeRouteTable(out, routes, linkNames(sys), numeric)
	return 0
}
