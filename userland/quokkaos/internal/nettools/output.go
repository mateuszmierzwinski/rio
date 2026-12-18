package nettools

import (
	"fmt"
	"io"
	"net/netip"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// classicFlags are the interface flags of SIOCGIFFLAGS, the 16 bits
// ifconfig prints as a number; Linux's netlink adds LOWER_UP and others above.
const classicFlags = 0xffff

// The scope names ifconfig gives IPv6 addresses, with Linux's scopeid.
var scopeNames = map[uint8]string{0: "0x0<global>", 253: "0x20<link>", 254: "0x10<host>"}

// report prints "name: err" and answers status 1.
func report(errOut io.Writer, name string, err error) int {
	_, _ = fmt.Fprintf(errOut, "%s: %v\n", name, err)
	return 1
}

// writeIfconfig is one interface's stanza, as net-tools' ifconfig prints it.
func writeIfconfig(out io.Writer, ifc iface) {
	l := ifc.link
	_, _ = fmt.Fprintf(out, "%s: flags=%d<%s>  mtu %d\n", l.Name, l.Flags&classicFlags, flagList(l.Flags), l.MTU)
	for _, a := range ifc.addrs {
		writeIfconfigAddr(out, a, l.Flags)
	}
	if l.Flags&flagLoopback != 0 {
		_, _ = fmt.Fprintf(out, "        loop  (Local Loopback)\n")
	} else {
		_, _ = fmt.Fprintf(out, "        ether %s  (Ethernet)\n", l.MAC)
	}
	writeIfconfigCounters(out, ifc.stats)
}

// writeIfconfigAddr is an inet or inet6 line.
func writeIfconfigAddr(out io.Writer, a netinfo.Addr, flags uint32) {
	p := a.Prefix
	if p.Addr().Is6() {
		_, _ = fmt.Fprintf(out, "        inet6 %s  prefixlen %d  scopeid %s\n", p.Addr(), p.Bits(), scopeNames[a.Scope])
		return
	}
	line := fmt.Sprintf("        inet %s  netmask %s", p.Addr(), netmask(p.Bits()))
	if flags&0x2 != 0 {
		line += fmt.Sprintf("  broadcast %s", broadcast(p))
	}
	_, _ = fmt.Fprintln(out, line)
}

// writeIfconfigCounters is the RX and TX lines, then the blank line
// between interfaces.
func writeIfconfigCounters(out io.Writer, s netinfo.DevStats) {
	_, _ = fmt.Fprintf(out, "        RX packets %d  bytes %d (%s)\n", s.RxPackets, s.RxBytes, humanBytes(s.RxBytes))
	_, _ = fmt.Fprintf(out, "        RX errors %d  dropped %d  overruns 0  frame 0\n", s.RxErrs, s.RxDrop)
	_, _ = fmt.Fprintf(out, "        TX packets %d  bytes %d (%s)\n", s.TxPackets, s.TxBytes, humanBytes(s.TxBytes))
	_, _ = fmt.Fprintf(out, "        TX errors %d  dropped %d overruns 0  carrier 0  collisions 0\n\n", s.TxErrs, s.TxDrop)
}

// writeRouteTable is route's (and netstat -r's) table. Without numeric the
// default route's destination reads "default".
func writeRouteTable(out io.Writer, routes []netinfo.Route, names map[int]string, numeric bool) {
	_, _ = fmt.Fprintln(out, "Kernel IP routing table")
	_, _ = fmt.Fprintln(out, "Destination     Gateway         Genmask         Flags Metric Ref    Use Iface")
	for _, r := range routes {
		if !r.Dst.Addr().Is4() {
			continue
		}
		dst := r.Dst.Addr().String()
		if !numeric && r.Dst.Bits() == 0 {
			dst = "default"
		}
		gw := netip.IPv4Unspecified()
		if r.Gateway.IsValid() {
			gw = r.Gateway
		}
		_, _ = fmt.Fprintf(out, "%-15s %-15s %-15s %-5s %-6d %-6d %3d %s\n", dst, gw, netmask(r.Dst.Bits()),
			routeFlags(r), r.Metric, 0, 0, names[r.OutIndex])
	}
}

// routeFlags is U, G for a gateway, H for a host route.
func routeFlags(r netinfo.Route) string {
	f := "U"
	if r.Gateway.IsValid() {
		f += "G"
	}
	if r.Dst.Bits() == 32 {
		f += "H"
	}
	return f
}

// writeSocketTable is netstat's connection table; owners fills -p's column.
func writeSocketTable(out io.Writer, socks []netinfo.Socket, o netstatOptions, owners map[uint64]netinfo.Process) {
	_, _ = fmt.Fprintf(out, "Active Internet connections (%s)\n", socketTitle(o))
	header := "Proto Recv-Q Send-Q Local Address           Foreign Address         State      "
	if o.programs {
		header += " PID/Program name"
	}
	_, _ = fmt.Fprintln(out, strings.TrimRight(header, " "))
	for _, s := range socks {
		line := fmt.Sprintf("%-5s %6d %6d %-23s %-23s %-11s", s.Proto, s.RxQueue, s.TxQueue, endpoint(s.Local),
			endpoint(s.Remote), s.State)
		if o.programs {
			line += " " + programColumn(owners, s.Inode)
		}
		_, _ = fmt.Fprintln(out, strings.TrimRight(line, " "))
	}
}

// socketTitle is what the table holds.
func socketTitle(o netstatOptions) string {
	switch {
	case o.all:
		return "servers and established"
	case o.listening:
		return "only servers"
	}
	return "w/o servers"
}

// writeInterfaceTable is netstat -i's table.
func writeInterfaceTable(out io.Writer, ifaces []iface) {
	const format = "%-10s %6v %8v %6v %6v %6v %8v %6v %6v %6v %s\n"
	_, _ = fmt.Fprintln(out, "Kernel Interface table")
	_, _ = fmt.Fprintf(out, format, "Iface", "MTU", "RX-OK", "RX-ERR", "RX-DRP", "RX-OVR", "TX-OK", "TX-ERR",
		"TX-DRP", "TX-OVR", "Flg")
	for _, ifc := range ifaces {
		s := ifc.stats
		_, _ = fmt.Fprintf(out, format, ifc.link.Name, ifc.link.MTU, s.RxPackets, s.RxErrs, s.RxDrop, 0,
			s.TxPackets, s.TxErrs, s.TxDrop, 0, flagLetters(ifc.link.Flags))
	}
}

// writeArpTable is arp's table: complete entries with their address,
// incomplete ones as "(incomplete)".
func writeArpTable(out io.Writer, entries []netinfo.ArpEntry) {
	const format = "%-24s %-7s %-19s %-5s %-15s %s\n"
	_, _ = fmt.Fprintf(out, format, "Address", "HWtype", "HWaddress", "Flags", "Mask", "Iface")
	for _, e := range entries {
		if e.Complete {
			_, _ = fmt.Fprintf(out, format, e.IP, "ether", e.MAC, "C", "", e.Device)
		} else {
			_, _ = fmt.Fprintf(out, format, e.IP, "", "(incomplete)", "", "", e.Device)
		}
	}
}

// writeArpBSD is arp -a: one sentence per entry.
func writeArpBSD(out io.Writer, entries []netinfo.ArpEntry) {
	for _, e := range entries {
		if e.Complete {
			_, _ = fmt.Fprintf(out, "? (%s) at %s [ether] on %s\n", e.IP, e.MAC, e.Device)
		} else {
			_, _ = fmt.Fprintf(out, "? (%s) at <incomplete> on %s\n", e.IP, e.Device)
		}
	}
}

// writePingHeader is ping's first line: the size with and without the IP
// and ICMP headers (IPv4), or the data size alone (IPv6), as iputils prints.
func writePingHeader(out io.Writer, o pingOptions) {
	if o.dst.Is6() {
		_, _ = fmt.Fprintf(out, "PING %s (%s) %d data bytes\n", o.host, o.dst, o.size)
		return
	}
	_, _ = fmt.Fprintf(out, "PING %s (%s) %d(%d) bytes of data.\n", o.host, o.dst, o.size, o.size+ipICMPHeader)
}

// writePingReply is one reply's line.
func writePingReply(out io.Writer, o pingOptions, r pingReply) {
	line := fmt.Sprintf("%d bytes from %s: icmp_seq=%d", r.bytes, o.dst, r.seq)
	if r.ttl >= 0 {
		line += fmt.Sprintf(" ttl=%d", r.ttl)
	}
	line += " time=" + millis(r.rtt) + " ms"
	if !r.intact {
		line += " (BAD DATA)"
	}
	_, _ = fmt.Fprintln(out, line)
}

// writePingSummary is the statistics after the last request or ^C.
func writePingSummary(out io.Writer, o pingOptions, st pingStats, elapsed time.Duration) {
	_, _ = fmt.Fprintf(out, "\n--- %s ping statistics ---\n", o.host)
	line := fmt.Sprintf("%d packets transmitted, %d received", st.sent, st.received)
	if st.corrupted > 0 {
		line += fmt.Sprintf(", %d corrupted", st.corrupted)
	}
	_, _ = fmt.Fprintf(out, "%s, %d%% packet loss, time %dms\n", line, lossPercent(st.sent, st.received),
		elapsed.Milliseconds())
	if st.received > 0 {
		s := summarize(st.rtts)
		_, _ = fmt.Fprintf(out, "rtt min/avg/max/mdev = %s/%s/%s/%s ms\n", millis(s.min), millis(s.avg),
			millis(s.max), millis(s.mdev))
	}
}
