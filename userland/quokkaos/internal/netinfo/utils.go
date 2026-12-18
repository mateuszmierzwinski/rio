package netinfo

import (
	"encoding/binary"
	"encoding/hex"
	"net/netip"
	"strconv"
	"strings"
)

// parseNumbers is the first want fields as decimal numbers.
func parseNumbers(fields []string, want int) ([]uint64, error) {
	if len(fields) < want {
		return nil, errBadLine
	}
	n := make([]uint64, want)
	for i := range n {
		v, err := strconv.ParseUint(fields[i], 10, 64)
		if err != nil {
			return nil, errBadLine
		}
		n[i] = v
	}
	return n, nil
}

// parseHexAddrPort is "0100007F:0016" (IPv4) or 32 hex digits and a port
// (IPv6): each 32-bit word of the address as it lies in memory on a
// little-endian machine, so its bytes are reversed in the text.
func parseHexAddrPort(s string) (netip.AddrPort, error) {
	addrText, portText, ok := strings.Cut(s, ":")
	port, err := strconv.ParseUint(portText, 16, 16)
	if !ok || err != nil || (len(addrText) != 8 && len(addrText) != 32) {
		return netip.AddrPort{}, quoted(errBadAddress, s)
	}
	raw, err := hex.DecodeString(addrText)
	if err != nil {
		return netip.AddrPort{}, quoted(errBadAddress, s)
	}
	for w := 0; w < len(raw); w += 4 {
		binary.BigEndian.PutUint32(raw[w:], binary.LittleEndian.Uint32(raw[w:]))
	}
	addr, _ := netip.AddrFromSlice(raw)
	return netip.AddrPortFrom(addr, uint16(port)), nil
}

// parseQueues is "tx_queue:rx_queue", both hex.
func parseQueues(s string) (uint64, uint64, error) {
	txText, rxText, ok := strings.Cut(s, ":")
	tx, err := strconv.ParseUint(txText, 16, 64)
	rx, err2 := strconv.ParseUint(rxText, 16, 64)
	if !ok || err != nil || err2 != nil {
		return 0, 0, errBadLine
	}
	return tx, rx, nil
}

// stateName is a table's state code by name: TCP's names, and for UDP only
// ESTABLISHED (connected) — an unconnected UDP socket has no state to show.
func stateName(proto, code string) string {
	code = strings.ToUpper(code)
	if strings.HasPrefix(proto, "udp") {
		if code == "01" {
			return "ESTABLISHED"
		}
		return ""
	}
	if name, ok := tcpStates[code]; ok {
		return name
	}
	return "UNKNOWN"
}

// inodeColumn is where a /proc/net socket line carries the inode: after sl,
// the two addresses, st, tx:rx, tr:tm, retrnsmt, uid and timeout.
const inodeColumn = 9

// inodeField is a socket line's inode; 0 for a line too short to have one.
func inodeField(f []string) (uint64, error) {
	if len(f) <= inodeColumn {
		return 0, nil
	}
	n, err := strconv.ParseUint(f[inodeColumn], 10, 64)
	if err != nil {
		return 0, errBadLine
	}
	return n, nil
}

// ParseSocketList is minikern's /proc/<pid>/ps/sockets: one inode number a
// line. A line that is not a number is skipped, not an error: the file
// describes a process that may be exiting as it is read.
func ParseSocketList(data []byte) []uint64 {
	var out []uint64
	for _, line := range dataLines(data) {
		if n, err := strconv.ParseUint(strings.TrimSpace(line), 10, 64); err == nil && n != 0 {
			out = append(out, n)
		}
	}
	return out
}

// SocketLinkInode is the inode of a Linux /proc/<pid>/fd link to a socket,
// "socket:[12345]"; false for a link to anything else.
func SocketLinkInode(link string) (uint64, bool) {
	rest, ok := strings.CutPrefix(link, "socket:[")
	if !ok {
		return 0, false
	}
	rest, ok = strings.CutSuffix(rest, "]")
	if !ok {
		return 0, false
	}
	n, err := strconv.ParseUint(rest, 10, 64)
	return n, err == nil && n != 0
}
