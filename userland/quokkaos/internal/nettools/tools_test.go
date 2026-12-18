package nettools

import (
	"errors"
	"strings"
	"testing"
)

var errKernel = errors.New("kernel said no")

func TestIfconfigShowsEveryInterfaceUp(t *testing.T) {
	out, _, st := runTool(fakeSystem{}, nil, nil, "ifconfig")
	want := `lo: flags=73<UP,LOOPBACK,RUNNING>  mtu 65536
        inet 127.0.0.1  netmask 255.0.0.0
        loop  (Local Loopback)
        RX packets 2  bytes 120 (120.0 B)
        RX errors 0  dropped 0  overruns 0  frame 0
        TX packets 2  bytes 120 (120.0 B)
        TX errors 0  dropped 0 overruns 0  carrier 0  collisions 0

eth0: flags=4163<UP,BROADCAST,RUNNING,MULTICAST>  mtu 1500
        inet 192.168.86.20  netmask 255.255.255.0  broadcast 192.168.86.255
        inet6 fe80::6ecf:39ff:fe00:5b2e  prefixlen 64  scopeid 0x20<link>
        ether 6c:cf:39:00:5b:2e  (Ethernet)
        RX packets 49  bytes 9292 (9.1 KiB)
        RX errors 0  dropped 2  overruns 0  frame 0
        TX packets 39  bytes 5782 (5.6 KiB)
        TX errors 0  dropped 0 overruns 0  carrier 0  collisions 0

`
	if st != 0 || out != want {
		t.Fatalf("status %d:\n%s", st, out)
	}
}

func TestIfconfigOneInterfaceAndRefusals(t *testing.T) {
	if out, _, st := runTool(fakeSystem{}, nil, nil, "ifconfig", "eth0"); st != 0 || strings.Contains(out, "lo:") || !strings.HasPrefix(out, "eth0:") {
		t.Fatalf("eth0: %d %q", st, out)
	}
	cases := map[string][]string{
		"no such interface": {"wlan0"}, "not supported": {"eth0", "down"}, "kernel said no": {},
	}
	for want, args := range cases {
		sys := fakeSystem{}
		if want == "kernel said no" {
			sys.err = errKernel
		}
		if _, errOut, st := runTool(sys, nil, nil, "ifconfig", args...); st != 1 || !strings.Contains(errOut, want) {
			t.Errorf("%v: %d %q", args, st, errOut)
		}
	}
	if _, _, st := runTool(fakeSystem{}, nil, nil, "ifconfig", "-z"); st != 2 {
		t.Errorf("bad option: %d", st)
	}
}

func TestRouteTable(t *testing.T) {
	out, _, st := runTool(fakeSystem{}, nil, nil, "route", "-n")
	want := `Kernel IP routing table
Destination     Gateway         Genmask         Flags Metric Ref    Use Iface
192.168.86.0    0.0.0.0         255.255.255.0   U     0      0        0 eth0
0.0.0.0         192.168.86.1    0.0.0.0         UG    0      0        0 eth0
10.1.2.3        192.168.86.9    255.255.255.255 UGH   0      0        0 eth0
`
	if st != 0 || out != want {
		t.Fatalf("status %d:\n%s", st, out)
	}
	if out, _, _ := runTool(fakeSystem{}, nil, nil, "route"); !strings.Contains(out, "\ndefault         192.168.86.1") {
		t.Fatalf("without -n:\n%s", out)
	}
	if _, errOut, st := runTool(fakeSystem{}, nil, nil, "route", "add", "default", "gw", "1.2.3.4", "metric", "5"); st != 1 || !strings.Contains(errOut, "not supported") {
		t.Fatalf("add with a metric: %d %q", st, errOut)
	}
	if out, _, _ := runTool(fakeSystem{}, nil, nil, "netstat", "-rn"); !strings.Contains(out, "Kernel IP routing table") {
		t.Fatalf("netstat -rn:\n%s", out)
	}
}

func TestNetstatSockets(t *testing.T) {
	sys := fakeSystem{sockets: boardSockets}
	out, _, st := runTool(sys, nil, nil, "netstat", "-tulpn")
	want := `Active Internet connections (only servers)
Proto Recv-Q Send-Q Local Address           Foreign Address         State       PID/Program name
tcp6       0      0 :::22                   :::*                    LISTEN      120/sshd
tcp6       0      0 :::8088                 :::*                    LISTEN      131/statsd
udp        0      0 0.0.0.0:7               0.0.0.0:*                           -
`
	if st != 0 || out != want {
		t.Fatalf("status %d:\n%s", st, out)
	}
	out, _, _ = runTool(sys, nil, nil, "netstat", "-n")
	if !strings.Contains(out, "(w/o servers)") || !strings.Contains(out, "tcp        0    588 192.168.86.20:22        192.168.86.242:38194    ESTABLISHED") ||
		strings.Contains(out, "LISTEN") {
		t.Fatalf("default:\n%s", out)
	}
	out, _, _ = runTool(fakeSystem{sockets: boardSockets, ownersErr: errKernel}, nil, nil, "netstat", "-tp")
	if !strings.Contains(out, "ESTABLISHED -") {
		t.Fatalf("-p without owners:\n%s", out)
	}
	out, _, _ = runTool(sys, nil, nil, "netstat", "-tp")
	if !strings.Contains(out, "ESTABLISHED 120/sshd") {
		t.Fatalf("-tp:\n%s", out)
	}
	out, _, _ = runTool(sys, nil, nil, "netstat", "-an", "-t")
	if !strings.Contains(out, "(servers and established)") || strings.Contains(out, "udp") || strings.Count(out, "\ntcp") != 3 {
		t.Fatalf("-ant:\n%s", out)
	}
}

func TestNetstatInterfacesAndErrors(t *testing.T) {
	out, _, st := runTool(fakeSystem{}, nil, nil, "netstat", "-i")
	if st != 0 || !strings.Contains(out, "Kernel Interface table") ||
		!strings.Contains(out, "eth0         1500       49      0      2      0       39      0      0      0 BMRU") ||
		!strings.Contains(out, "LRU") {
		t.Fatalf("%d:\n%s", st, out)
	}
	if _, errOut, st := runTool(fakeSystem{err: errKernel}, nil, nil, "netstat", "-t"); st != 1 || !strings.Contains(errOut, "kernel said no") {
		t.Fatalf("%d %q", st, errOut)
	}
	if _, _, st := runTool(fakeSystem{}, nil, nil, "netstat", "extra"); st != 2 {
		t.Fatalf("operand: %d", st)
	}
}

func TestArp(t *testing.T) {
	out, _, st := runTool(fakeSystem{}, nil, nil, "arp", "-n")
	want := `Address                  HWtype  HWaddress           Flags Mask            Iface
192.168.86.1             ether   80:61:5f:0e:d3:22   C                     eth0
192.168.86.5                     (incomplete)                              eth0
`
	if st != 0 || out != want {
		t.Fatalf("status %d:\n%q", st, out)
	}
	out, _, _ = runTool(fakeSystem{}, nil, nil, "arp", "-a")
	if out != "? (192.168.86.1) at 80:61:5f:0e:d3:22 [ether] on eth0\n? (192.168.86.5) at <incomplete> on eth0\n" {
		t.Fatalf("-a: %q", out)
	}
	if out, _, _ := runTool(fakeSystem{}, nil, nil, "arp", "-a", "192.168.86.1"); strings.Count(out, "\n") != 1 {
		t.Fatalf("one host: %q", out)
	}
	if _, errOut, st := runTool(fakeSystem{}, nil, nil, "arp", "-i", "wlan0"); st != 1 || errOut != "arp: in 2 entries no match found.\n" {
		t.Fatalf("no match: %d %q", st, errOut)
	}
	if _, errOut, st := runTool(fakeSystem{}, nil, nil, "arp", "-d", "192.168.86.1"); st != 1 || !strings.Contains(errOut, "not supported") {
		t.Fatalf("-d: %d %q", st, errOut)
	}
	if _, _, st := runTool(fakeSystem{err: errKernel}, nil, nil, "arp"); st != 1 {
		t.Fatal("a kernel error was not reported")
	}
}

func TestIfconfigSetsAndClearsTheAddress(t *testing.T) {
	cases := map[string][]string{
		"set 2 10.1.2.3/16":      {"eth0", "10.1.2.3", "netmask", "255.255.0.0"},
		"set 2 10.1.2.3/24":      {"eth0", "10.1.2.3/24"},
		"set 2 172.16.0.9/16":    {"eth0", "172.16.0.9"}, // class B
		"del 2 192.168.86.20/24": {"eth0", "0.0.0.0"},
	}
	for want, args := range cases {
		ch := &fakeChanger{}
		if _, errOut, st := runChange(fakeSystem{}, ch, nil, nil, "ifconfig", args...); st != 0 || len(ch.calls) != 1 || ch.calls[0] != want {
			t.Errorf("%v: %d %q %v", args, st, errOut, ch.calls)
		}
	}
	ch := &fakeChanger{}
	if _, _, st := runChange(fakeSystem{}, ch, nil, nil, "ifconfig", "eth0", "up"); st != 0 || len(ch.calls) != 0 {
		t.Errorf("up: %d %v", st, ch.calls)
	}
}

func TestIfconfigChangeRefusals(t *testing.T) {
	cases := map[string][]string{
		"no such interface": {"wlan0", "10.0.0.1"},
		"not supported":     {"eth0", "mtu", "9000"},
		"bad address":       {"eth0", "10.0.0"},
		"bad netmask":       {"eth0", "10.0.0.1", "netmask", "255.0.255.0"},
		"permission denied": {"eth0", "10.0.0.1"},
	}
	for want, args := range cases {
		ch := &fakeChanger{err: errors.New("permission denied")}
		if _, errOut, st := runChange(fakeSystem{}, ch, nil, nil, "ifconfig", args...); st != 1 || !strings.Contains(errOut, want) {
			t.Errorf("%v: %d %q", args, st, errOut)
		}
	}
}

func TestRouteAddsAndDeletes(t *testing.T) {
	cases := map[string][]string{
		"add 0.0.0.0/0 via 192.168.86.1 dev 0":   {"add", "default", "gw", "192.168.86.1"},
		"add 10.9.0.0/16 via 192.168.86.9 dev 2": {"add", "-net", "10.9.0.0", "netmask", "255.255.0.0", "gw", "192.168.86.9", "dev", "eth0"},
		"add 10.9.0.0/16 via invalid IP dev 0":   {"add", "-net", "10.9.1.2/16"},
		"del 10.1.2.3/32 via invalid IP dev 0":   {"del", "-host", "10.1.2.3"},
		"del 0.0.0.0/0 via invalid IP dev 0":     {"-n", "del", "default"},
		"add 10.0.0.0/8 via 192.168.86.9 dev 0":  {"add", "-net", "10.0.0.0", "gateway", "192.168.86.9"},
	}
	for want, args := range cases {
		ch := &fakeChanger{}
		if _, errOut, st := runChange(fakeSystem{}, ch, nil, nil, "route", args...); st != 0 || len(ch.calls) != 1 || ch.calls[0] != want {
			t.Errorf("%v: %d %q %v", args, st, errOut, ch.calls)
		}
	}
}

func TestRouteChangeRefusals(t *testing.T) {
	cases := map[string][]string{
		"usage: route":      {"add"},
		"not supported":     {"add", "default", "gw", "192.168.86.1", "metric", "5"},
		"bad address":       {"add", "default", "gw", "fe80::1"},
		"no such interface": {"add", "-net", "10.0.0.0/8", "dev", "wlan0"},
		"file exists":       {"add", "default", "gw", "192.168.86.1"},
	}
	for want, args := range cases {
		ch := &fakeChanger{err: errors.New("file exists")}
		if _, errOut, st := runChange(fakeSystem{}, ch, nil, nil, "route", args...); st != 1 || !strings.Contains(errOut, want) {
			t.Errorf("%v: %d %q", args, st, errOut)
		}
	}
}
