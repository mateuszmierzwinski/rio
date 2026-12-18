package netinfo

import (
	"bufio"
	"bytes"
	"net/netip"
	"strconv"
	"strings"
)

// tcpStates is Linux's TCP state numbers (include/net/tcp_states.h), as
// /proc/net/tcp writes them, by name.
var tcpStates = map[string]string{
	"01": "ESTABLISHED", "02": "SYN_SENT", "03": "SYN_RECV", "04": "FIN_WAIT1", "05": "FIN_WAIT2",
	"06": "TIME_WAIT", "07": "CLOSE", "08": "CLOSE_WAIT", "09": "LAST_ACK", "0A": "LISTEN", "0B": "CLOSING",
}

// devFields is how many numbers follow "name:" on a /proc/net/dev line.
const devFields = 16

// ParseDev reads /proc/net/dev: each interface's counters, by name. The two
// header lines are skipped.
func ParseDev(data []byte) (map[string]DevStats, error) {
	stats := map[string]DevStats{}
	for _, line := range dataLines(data) {
		name, rest, ok := strings.Cut(line, ":")
		if !ok || strings.Contains(name, "|") {
			continue // a header line
		}
		n, err := parseNumbers(strings.Fields(rest), devFields)
		if err != nil {
			return nil, quoted(err, line)
		}
		stats[strings.TrimSpace(name)] = DevStats{
			RxBytes: n[0], RxPackets: n[1], RxErrs: n[2], RxDrop: n[3],
			TxBytes: n[8], TxPackets: n[9], TxErrs: n[10], TxDrop: n[11],
		}
	}
	return stats, nil
}

// ParseArp reads /proc/net/arp, header skipped.
func ParseArp(data []byte) ([]ArpEntry, error) {
	var entries []ArpEntry
	for i, line := range dataLines(data) {
		if i == 0 {
			continue
		}
		e, err := parseArpLine(line)
		if err != nil {
			return nil, err
		}
		entries = append(entries, e)
	}
	return entries, nil
}

// parseArpLine is one /proc/net/arp line: address, type, flags, hardware
// address, mask, device.
func parseArpLine(line string) (ArpEntry, error) {
	f := strings.Fields(line)
	if len(f) != 6 {
		return ArpEntry{}, quoted(errBadLine, line)
	}
	ip, err := netip.ParseAddr(f[0])
	hwType, err2 := strconv.ParseUint(strings.TrimPrefix(f[1], "0x"), 16, 32)
	flags, err3 := strconv.ParseUint(strings.TrimPrefix(f[2], "0x"), 16, 32)
	if err != nil || err2 != nil || err3 != nil {
		return ArpEntry{}, quoted(errBadLine, line)
	}
	return ArpEntry{IP: ip, HWType: uint32(hwType), Flags: uint32(flags), MAC: f[3], Device: f[5],
		Complete: flags&0x2 != 0}, nil
}

// ParseSockets reads /proc/net/{tcp,tcp6,udp,udp6}; proto is which, and
// decides the address width and how states are named.
func ParseSockets(data []byte, proto string) ([]Socket, error) {
	var socks []Socket
	for i, line := range dataLines(data) {
		if i == 0 {
			continue
		}
		s, err := parseSocketLine(line, proto)
		if err != nil {
			return nil, err
		}
		socks = append(socks, s)
	}
	return socks, nil
}

// parseSocketLine is one table line: "sl: local remote st tx:rx …".
func parseSocketLine(line, proto string) (Socket, error) {
	f := strings.Fields(line)
	if len(f) < 5 {
		return Socket{}, quoted(errBadLine, line)
	}
	local, err := parseHexAddrPort(f[1])
	if err != nil {
		return Socket{}, err
	}
	remote, err := parseHexAddrPort(f[2])
	if err != nil {
		return Socket{}, err
	}
	tx, rx, err := parseQueues(f[4])
	if err != nil {
		return Socket{}, quoted(err, line)
	}
	inode, err := inodeField(f)
	if err != nil {
		return Socket{}, quoted(err, line)
	}
	return Socket{Proto: proto, Local: local, Remote: remote, State: stateName(proto, f[3]),
		TxQueue: tx, RxQueue: rx, Inode: inode}, nil
}

// dataLines is data's non-empty lines.
func dataLines(data []byte) []string {
	var lines []string
	sc := bufio.NewScanner(bytes.NewReader(data))
	for sc.Scan() {
		if line := strings.TrimSpace(sc.Text()); line != "" {
			lines = append(lines, line)
		}
	}
	return lines
}
