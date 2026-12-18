// manyfds — one Go program with many sockets in its poller at once.
//
// Go registers every socket with a single epoll instance. The kernel
// allowed 32 watches per instance, so the 33rd registration failed ENOSPC,
// and Go reports that from Accept or Dial; sshd hit it serving a dozen
// logins and exited (docs/STABILITY.md K14). Pipes do not show it: Go falls
// back to blocking I/O when a pipe cannot be polled. This holds -conns
// loopback TCP connections open at once (two sockets each, plus the
// listener), moves a message through every one, and exits 0 when all
// arrived.
package main

import (
	"flag"
	"fmt"
	"io"
	"net"
	"os"
	"sync"
)

var conns = flag.Int("conns", 25, "connections held open at once (two sockets each; the TCP table has 64 slots)")

func main() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-conns N]\n\nMany sockets in one poller.\n\n", os.Args[0])
		flag.PrintDefaults()
	}
	flag.Parse()
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		fail("listen", err)
	}
	clients, servers, err := open(ln, *conns)
	if err != nil {
		fail("open", err)
	}
	if bad := exchange(clients, servers); bad != 0 {
		fmt.Printf("manyfds: FAIL %d of %d connections did not carry their message\n", bad, *conns)
		os.Exit(1)
	}
	fmt.Printf("manyfds: %d connections, %d sockets polled at once: ok\n", *conns, 2**conns+1)
}

// fail reports a setup error and exits 1.
func fail(what string, err error) {
	fmt.Printf("manyfds: FAIL %s: %v\n", what, err)
	os.Exit(1)
}

// open dials n connections to ln and accepts each, all left open.
func open(ln net.Listener, n int) ([]net.Conn, []net.Conn, error) {
	clients, servers := make([]net.Conn, n), make([]net.Conn, n)
	for i := range clients {
		c, err := net.Dial("tcp", ln.Addr().String())
		if err != nil {
			return nil, nil, fmt.Errorf("dial %d: %w", i, err)
		}
		s, err := ln.Accept()
		if err != nil {
			return nil, nil, fmt.Errorf("accept %d: %w", i, err)
		}
		clients[i], servers[i] = c, s
	}
	return clients, servers, nil
}

// exchange sends one message on every connection and reads it on the
// other side, all at once, returning how many did not arrive intact.
func exchange(clients, servers []net.Conn) int {
	var wg sync.WaitGroup
	var mu sync.Mutex
	bad := 0
	for i := range clients {
		wg.Add(1)
		go func(i int) {
			defer wg.Done()
			want := fmt.Sprintf("message %d", i)
			go func() {
				clients[i].Write([]byte(want))
				clients[i].Close()
			}()
			got, err := io.ReadAll(servers[i])
			if err != nil || string(got) != want {
				mu.Lock()
				bad++
				mu.Unlock()
			}
		}(i)
	}
	wg.Wait()
	return bad
}
