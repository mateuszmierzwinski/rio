package nettools

import (
	"context"
	"fmt"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// ifconfigTool shows the interfaces, as net-tools' ifconfig does, and sets
// an interface's IPv4 address: `ifconfig eth0 10.0.0.5 netmask 255.0.0.0`,
// `ifconfig eth0 10.0.0.5/8`, `ifconfig eth0 0.0.0.0` to take it away. A
// change over SSH can cut the session it was typed in; that is the
// administrator's call, as on any Linux machine.
type ifconfigTool struct {
	sys System
	ch  Changer
}

func (t ifconfigTool) Run(_ context.Context, args []string, out, errOut io.Writer) int {
	fs := getopt.NewFlagSet("ifconfig", "ifconfig [-a] [interface [address[/len] [netmask mask] | 0.0.0.0 | up]]", errOut)
	all := fs.Bool("a", false, "show every interface, including those that are down")
	operands, err := getopt.Parse(fs, args, "a", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) > 1 {
		return t.change(operands[0], operands[1:], errOut)
	}
	ifaces, err := gatherInterfaces(t.sys)
	if err != nil {
		return report(errOut, "ifconfig", err)
	}
	return t.show(ifaces, operands, *all, out, errOut)
}

// change applies `ifconfig <name> <words>`.
func (t ifconfigTool) change(name string, words []string, errOut io.Writer) int {
	req, err := parseIfconfigChange(words)
	if err != nil {
		return report(errOut, "ifconfig", err)
	}
	links, err := t.sys.Links()
	if err != nil {
		return report(errOut, "ifconfig", err)
	}
	index, err := indexOf(links, name)
	switch {
	case err != nil:
	case req.up:
		return 0 // the kernel's interfaces are always up
	case req.clear:
		err = t.clear(index)
	default:
		err = t.ch.SetAddr(index, req.addr)
	}
	if err != nil {
		return report(errOut, "ifconfig", fmt.Errorf("%s: %w", name, err))
	}
	return 0
}

// clear takes away the interface's IPv4 address, if it has one.
func (t ifconfigTool) clear(index int) error {
	addrs, err := t.sys.Addrs()
	if err != nil {
		return err
	}
	if p, ok := ipv4Of(addrs, index); ok {
		return t.ch.DelAddr(index, p)
	}
	return nil
}

// show prints the one interface named, or every one (up ones only without
// -a).
func (t ifconfigTool) show(ifaces []iface, operands []string, all bool, out, errOut io.Writer) int {
	shown := 0
	for _, ifc := range ifaces {
		named := len(operands) == 1 && ifc.link.Name == operands[0]
		if named || (len(operands) == 0 && (all || ifc.link.Flags&flagUp != 0)) {
			writeIfconfig(out, ifc)
			shown++
		}
	}
	if len(operands) == 1 && shown == 0 {
		return report(errOut, "ifconfig", fmt.Errorf("%s: %w", operands[0], errNoSuchInterface))
	}
	return 0
}
