package netos

import (
	"net"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// writeFile makes a file under dir, with its directories.
func writeFile(t *testing.T, dir, rel, text string) {
	t.Helper()
	p := filepath.Join(dir, rel)
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, []byte(text), 0o600); err != nil {
		t.Fatal(err)
	}
}

func TestSocketOwnersOnMinikern(t *testing.T) {
	proc := t.TempDir()
	writeFile(t, proc, "ps/by-pid/12/name", "sshd\n")
	writeFile(t, proc, "ps/by-pid/12/sockets", "3\n5\n")
	writeFile(t, proc, "ps/by-pid/30/name", "statsd\n")
	writeFile(t, proc, "ps/by-pid/30/sockets", "4\n5\n") // 5 is a descriptor it inherited from 12
	writeFile(t, proc, "ps/by-pid/self/name", "ignored\n")
	owners, err := system{proc: proc}.SocketOwners()
	if err != nil {
		t.Fatal(err)
	}
	want := map[uint64]netinfo.Process{3: {PID: 12, Name: "sshd"}, 5: {PID: 12, Name: "sshd"}, 4: {PID: 30, Name: "statsd"}}
	if len(owners) != len(want) {
		t.Fatalf("%v", owners)
	}
	for ino, p := range want {
		if owners[ino] != p {
			t.Errorf("inode %d: %+v, want %+v", ino, owners[ino], p)
		}
	}
}

func TestSocketOwnersOnLinux(t *testing.T) {
	proc := t.TempDir()
	writeFile(t, proc, "40/comm", "nginx\n")
	if err := os.MkdirAll(filepath.Join(proc, "40/fd"), 0o755); err != nil {
		t.Fatal(err)
	}
	for fd, target := range map[string]string{"3": "socket:[77]", "4": "/dev/null", "5": "pipe:[9]"} {
		if err := os.Symlink(target, filepath.Join(proc, "40/fd", fd)); err != nil {
			t.Fatal(err)
		}
	}
	writeFile(t, proc, "41/comm", "no-descriptors\n")
	owners, err := system{proc: proc}.SocketOwners()
	if err != nil || len(owners) != 1 || owners[77] != (netinfo.Process{PID: 40, Name: "nginx"}) {
		t.Fatalf("%v %v", owners, err)
	}
}

func TestSocketOwnersWithoutProc(t *testing.T) {
	if _, err := (system{proc: filepath.Join(t.TempDir(), "missing")}).SocketOwners(); err == nil {
		t.Fatal("no error for a missing /proc")
	}
}

func TestReadNameUnreadable(t *testing.T) {
	if readName(filepath.Join(t.TempDir(), "missing")) != "?" {
		t.Fatal("an unreadable name was not ?")
	}
}

// The real kernel: a listener this test opens is found, and held by this
// process. On the board this is minikern's inode column and ps/sockets.
func TestSocketOwnersFindThisProcess(t *testing.T) {
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Skipf("cannot listen here: %v", err)
	}
	defer func() { _ = ln.Close() }()
	port := uint16(ln.Addr().(*net.TCPAddr).Port) // #nosec G115 -- a port
	sys := NewSystem()
	ino := listenerInode(t, sys.(system), port)
	owners, err := sys.SocketOwners()
	if err != nil {
		t.Fatal(err)
	}
	if owners[ino].PID != os.Getpid() {
		t.Fatalf("inode %d is held by %+v, not this process (%d)", ino, owners[ino], os.Getpid())
	}
}

// listenerInode is the inode /proc/net gives the listener on port.
func listenerInode(t *testing.T, s system, port uint16) uint64 {
	t.Helper()
	for _, table := range []string{"tcp", "tcp6"} {
		socks, err := s.Sockets(table)
		if err != nil {
			t.Fatal(err)
		}
		for _, so := range socks {
			if so.Local.Port() == port && so.State == "LISTEN" && so.Inode != 0 {
				return so.Inode
			}
		}
	}
	t.Fatalf("no listener on port %d with an inode in /proc/net", port)
	return 0
}

func TestAddOwnerKeepsTheFirst(t *testing.T) {
	owners := map[uint64]netinfo.Process{}
	addOwner(owners, []uint64{1, 2}, netinfo.Process{PID: 5, Name: "a"})
	addOwner(owners, []uint64{2, 3}, netinfo.Process{PID: 9, Name: "b"})
	if owners[2].PID != 5 || owners[3].PID != 9 || len(owners) != 3 {
		t.Fatalf("%v", owners)
	}
}
