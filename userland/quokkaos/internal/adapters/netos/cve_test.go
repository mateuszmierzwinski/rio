package netos

import (
	"errors"
	"syscall"
	"testing"
	"time"
)

// The ping-socket CVE class, against whatever kernel runs the test: Linux
// on the host, minikern when cross-built and run on the board. A ping
// socket is unprivileged, so everything it could be used for against
// another program or another host is refused by the kernel, not by ping.

// pingSocket is a raw ping socket, or a skip where the kernel has none.
func pingSocket(t *testing.T) int {
	t.Helper()
	fd, err := syscall.Socket(syscall.AF_INET, syscall.SOCK_DGRAM, syscall.IPPROTO_ICMP)
	if err != nil {
		t.Skipf("no ping sockets here: %v", err)
	}
	t.Cleanup(func() { _ = syscall.Close(fd) })
	tv := syscall.NsecToTimeval(int64(300 * time.Millisecond))
	if err := syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &tv); err != nil {
		t.Fatalf("SO_RCVTIMEO: %v", err)
	}
	return fd
}

var loopback = &syscall.SockaddrInet4{Addr: [4]byte{127, 0, 0, 1}}

// Only echo requests leave: a program cannot forge an echo reply, a
// redirect or an unreachable (types 0, 5, 3) to another host.
func TestCVEPingSocketSendsOnlyEchoRequests(t *testing.T) {
	fd := pingSocket(t)
	for _, typ := range []byte{0, 3, 5, 13} {
		msg := []byte{typ, 0, 0, 0, 0, 0, 0, 1}
		if err := syscall.Sendto(fd, msg, 0, loopback); !errors.Is(err, syscall.EINVAL) {
			t.Errorf("type %d sent: %v", typ, err)
		}
	}
	if err := syscall.Sendto(fd, []byte{8, 0, 0}, 0, loopback); err == nil {
		t.Error("a message shorter than its header was sent")
	}
}

// One request cannot draw a reply from every host on the segment (the smurf
// amplifier): broadcast is refused without SO_BROADCAST.
func TestCVEPingSocketRefusesBroadcast(t *testing.T) {
	fd := pingSocket(t)
	msg := []byte{8, 0, 0, 0, 0, 0, 0, 1}
	err := syscall.Sendto(fd, msg, 0, &syscall.SockaddrInet4{Addr: [4]byte{255, 255, 255, 255}})
	if err == nil {
		t.Fatal("an echo request went to the broadcast address")
	}
}

// A reply is only its socket's: the kernel writes the identifier, so a
// program that writes another's cannot read the other's replies.
func TestCVEPingSocketRepliesStayWithTheirSocket(t *testing.T) {
	a, b := pingSocket(t), pingSocket(t)
	msg := []byte{8, 0, 0, 0, 0xbe, 0xef, 0, 7, 'm', 'i', 'n', 'e'}
	if err := syscall.Sendto(a, msg, 0, loopback); err != nil {
		t.Skipf("send refused here: %v", err)
	}
	buf := make([]byte, 64)
	n, _, err := syscall.Recvfrom(a, buf, 0)
	if err != nil || n != len(msg) || buf[0] != 0 || buf[7] != 7 {
		t.Fatalf("the sender's reply: %d %v", n, err)
	}
	if _, _, err := syscall.Recvfrom(b, buf, 0); !errors.Is(err, syscall.EAGAIN) {
		t.Fatalf("another socket read the reply: %v", err)
	}
}

// An oversized request is refused whole, never truncated or fragmented.
func TestCVEPingSocketRefusesOversizedRequests(t *testing.T) {
	fd := pingSocket(t)
	msg := make([]byte, 70000)
	msg[0] = 8
	if err := syscall.Sendto(fd, msg, 0, loopback); err == nil {
		t.Fatal("a 70000-byte echo request was accepted")
	}
}

// A receive timeout is honoured (an LP64 timeval read as two 32-bit fields
// once made every short timeout "for ever"), and a malformed one refused.
func TestCVESocketTimeoutIsHonouredAndChecked(t *testing.T) {
	fd := pingSocket(t)
	start := time.Now()
	if _, _, err := syscall.Recvfrom(fd, make([]byte, 64), 0); !errors.Is(err, syscall.EAGAIN) {
		t.Fatalf("an empty socket answered %v", err)
	}
	if waited := time.Since(start); waited > 3*time.Second {
		t.Fatalf("a 300 ms timeout waited %v", waited)
	}
	bad := syscall.Timeval{Sec: 0, Usec: 2000000}
	if err := syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &bad); !errors.Is(err, syscall.EDOM) {
		t.Fatalf("2,000,000 microseconds accepted: %v", err)
	}
}

// Netlink's getsockname is a netlink address (it came back as an IPv4 one,
// and Go's interface listing failed with EINVAL).
func TestCVENetlinkNameIsANetlinkAddress(t *testing.T) {
	fd, err := syscall.Socket(syscall.AF_NETLINK, syscall.SOCK_RAW, syscall.NETLINK_ROUTE)
	if err != nil {
		t.Skipf("no netlink here: %v", err)
	}
	defer func() { _ = syscall.Close(fd) }()
	if err := syscall.Bind(fd, &syscall.SockaddrNetlink{Family: syscall.AF_NETLINK}); err != nil {
		t.Fatal(err)
	}
	sa, err := syscall.Getsockname(fd)
	if _, ok := sa.(*syscall.SockaddrNetlink); err != nil || !ok {
		t.Fatalf("%T %v", sa, err)
	}
}
