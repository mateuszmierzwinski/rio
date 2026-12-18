package nettools

import (
	"context"
	"fmt"
	"io"
	"net/netip"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// arpTool shows the ARP cache, as net-tools' arp does: a table, or with
// -a BSD's one line per entry. -d and -s (changing it) are refused.
type arpTool struct{ sys System }

func (t arpTool) Run(_ context.Context, args []string, out, errOut io.Writer) int {
	fs := getopt.NewFlagSet("arp", "arp [-a] [-n] [-i interface] [host]", errOut)
	bsd := fs.Bool("a", false, "BSD style: one line per entry")
	_ = fs.Bool("n", false, "show addresses as numbers (always: there is no reverse lookup)")
	device := fs.String("i", "", "only entries on this interface")
	del := fs.Bool("d", false, "delete an entry (not supported)")
	set := fs.Bool("s", false, "set an entry (not supported)")
	operands, err := getopt.Parse(fs, args, "andsv", "i")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if *del || *set || len(operands) > 1 {
		return report(errOut, "arp", errNotSupported)
	}
	entries, err := t.sys.Arp()
	if err != nil {
		return report(errOut, "arp", err)
	}
	return showArp(filterArp(entries, *device, operands), *bsd, len(entries), out, errOut)
}

// filterArp is the entries on device (any when empty) for the host named
// (any when none).
func filterArp(entries []netinfo.ArpEntry, device string, operands []string) []netinfo.ArpEntry {
	var host netip.Addr
	if len(operands) == 1 {
		host, _ = netip.ParseAddr(operands[0])
	}
	var keep []netinfo.ArpEntry
	for _, e := range entries {
		if (device == "" || e.Device == device) && (len(operands) == 0 || e.IP == host) {
			keep = append(keep, e)
		}
	}
	return keep
}

// showArp prints the entries, or net-tools' "no match" line when a filter
// left none of a non-empty cache.
func showArp(entries []netinfo.ArpEntry, bsd bool, total int, out, errOut io.Writer) int {
	if len(entries) == 0 && total > 0 {
		_, _ = fmt.Fprintf(errOut, "arp: in %d entries no match found.\n", total)
		return 1
	}
	if bsd {
		writeArpBSD(out, entries)
	} else {
		writeArpTable(out, entries)
	}
	return 0
}
