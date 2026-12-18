// Package netinfo reads what the kernel says about the network: the
// /proc/net files (interface counters, the ARP cache, the TCP and UDP
// tables) and the netlink dumps of links, addresses and routes, in Linux's
// formats. It only parses: the files and dumps are read by an adapter.
package netinfo

import (
	"net"
	"net/netip"
)

// Link is one network interface, as RTM_GETLINK describes it.
type Link struct {
	Index int
	Name  string
	Flags uint32 // Linux's IFF_* bits
	MTU   int
	MAC   net.HardwareAddr
	Type  uint16 // ARPHRD_*: 1 Ethernet, 772 loopback
}

// Addr is one address on a link, as RTM_GETADDR describes it.
type Addr struct {
	Index  int
	Prefix netip.Prefix // the address and its prefix length
	Scope  uint8        // RT_SCOPE_*: 0 universe, 253 link, 254 host
}

// Route is one route, as RTM_GETROUTE describes it. A zero Gateway is
// on-link.
type Route struct {
	Dst      netip.Prefix
	Gateway  netip.Addr
	OutIndex int
	Metric   int
}

// DevStats is one interface's line of /proc/net/dev.
type DevStats struct {
	RxBytes, RxPackets, RxErrs, RxDrop uint64
	TxBytes, TxPackets, TxErrs, TxDrop uint64
}

// ArpEntry is one line of /proc/net/arp.
type ArpEntry struct {
	IP       netip.Addr
	HWType   uint32
	Flags    uint32 // 0x2: complete
	MAC      string
	Device   string
	Complete bool
}

// Socket is one line of /proc/net/{tcp,tcp6,udp,udp6}.
type Socket struct {
	Proto   string // tcp, tcp6, udp, udp6
	Local   netip.AddrPort
	Remote  netip.AddrPort
	State   string // TCP's state name; for UDP ESTABLISHED when connected, "" otherwise
	TxQueue uint64
	RxQueue uint64
	Inode   uint64 // the socket's inode number; 0 when the kernel holds it itself
}

// Process is who holds a socket: netstat -p's PID/Program name.
type Process struct {
	PID  int
	Name string
}
