// echostress — the network side of a long board stress run.
//
// It serves a TCP echo and a UDP echo for the host to hammer
// (test/hil/stress.py checks every byte it gets back), and runs -loop
// goroutines that do the same to the TCP echo over 127.0.0.1 inside the
// board, each checking its own echo. A wrong byte back is the failure this
// exists to catch: it prints FAIL with the numbers and exits 1. Every 30 s
// it prints one status line, so a silent program is a stalled one. It exits
// 0 after -for (0: until killed).
package main

import (
	"bytes"
	"flag"
	"fmt"
	"io"
	"net"
	"os"
	"sync/atomic"
	"time"
)

var (
	tcpAddr = flag.String("tcp", ":7300", "TCP echo listen address")
	udpAddr = flag.String("udp", ":7301", "UDP echo listen address")
	loops   = flag.Int("loop", 4, "loopback client goroutines over 127.0.0.1")
	runFor  = flag.Duration("for", 0, "stop after this long (0: until killed)")
	half    = flag.Bool("halfclose", true, "loopback clients half-close and read to EOF (else read exactly what they sent)")
	size    = flag.Int("size", 32*1024, "loopback block size in bytes (each round adds round%4096)")
	pace    = flag.Duration("pace", 0, "pause between a loopback client's rounds (0: flat out)")
)

// counters the status line reports.
var accepted, echoedTCP, echoedUDP, loopRounds atomic.Int64

func main() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\nTCP/UDP echo for the board stress run.\n\n", os.Args[0])
		flag.PrintDefaults()
	}
	flag.Parse()
	ln, err := net.Listen("tcp", *tcpAddr)
	must(err)
	pc, err := net.ListenPacket("udp", *udpAddr)
	must(err)
	go serveTCP(ln)
	go serveUDP(pc)
	port := ln.Addr().(*net.TCPAddr).Port
	for i := 0; i < *loops; i++ {
		go loopClient(i, port)
	}
	fmt.Printf("echo: serving tcp %s udp %s, %d loopback clients\n", ln.Addr(), pc.LocalAddr(), *loops)
	report(*runFor)
}

// must exits on a setup error.
func must(err error) {
	if err != nil {
		fmt.Println("echo: FAIL setup:", err)
		os.Exit(1)
	}
}

// report prints the status line every 30 s until d has passed (forever for 0).
func report(d time.Duration) {
	start := time.Now()
	for tick := time.NewTicker(30 * time.Second); ; <-tick.C {
		fmt.Printf("echo: %.0fs accepted %d tcp_bytes %d udp_packets %d loop_rounds %d\n",
			time.Since(start).Seconds(), accepted.Load(), echoedTCP.Load(), echoedUDP.Load(), loopRounds.Load())
		if d > 0 && time.Since(start) >= d {
			fmt.Println("echo: done")
			os.Exit(0)
		}
	}
}

// serveTCP echoes every connection until its peer closes.
func serveTCP(ln net.Listener) {
	for {
		c, err := ln.Accept()
		if err != nil {
			fmt.Println("echo: FAIL accept:", err)
			os.Exit(1)
		}
		accepted.Add(1)
		go func() {
			defer c.Close()
			n, _ := io.Copy(c, c)
			echoedTCP.Add(n)
		}()
	}
}

// serveUDP sends every datagram back to its sender.
func serveUDP(pc net.PacketConn) {
	buf := make([]byte, 65536)
	for {
		n, from, err := pc.ReadFrom(buf)
		if err != nil {
			fmt.Println("echo: FAIL udp read:", err)
			os.Exit(1)
		}
		if _, err := pc.WriteTo(buf[:n], from); err == nil {
			echoedUDP.Add(1)
		}
	}
}

// loopClient round-trips a block that differs per client and round through
// the TCP echo over loopback, for ever, and exits the program on a wrong byte.
func loopClient(id, port int) {
	addr := fmt.Sprintf("127.0.0.1:%d", port)
	for round := 0; ; round++ {
		want := pattern(id, round, *size+round%4096)
		got, err := roundTrip(addr, want)
		if err != nil {
			fmt.Printf("echo: loop %d round %d: %v (retrying)\n", id, round, err)
			time.Sleep(time.Second)
			continue
		}
		if !bytes.Equal(got, want) {
			fmt.Printf("echo: FAIL loop %d round %d: %d bytes back, first difference at %d\n",
				id, round, len(got), firstDifference(got, want))
			os.Exit(1)
		}
		loopRounds.Add(1)
		time.Sleep(*pace)
	}
}

// roundTrip writes want on a fresh connection and reads the echo back: to
// EOF after a half-close (-halfclose), else exactly len(want) bytes.
func roundTrip(addr string, want []byte) ([]byte, error) {
	c, err := net.DialTimeout("tcp", addr, 10*time.Second)
	if err != nil {
		return nil, err
	}
	defer c.Close()
	must(c.SetDeadline(time.Now().Add(60 * time.Second)))
	go func() {
		c.Write(want)
		if *half {
			c.(*net.TCPConn).CloseWrite()
		}
	}()
	if *half {
		return io.ReadAll(c)
	}
	got := make([]byte, len(want))
	n, err := io.ReadFull(c, got)
	return got[:n], err
}

// pattern is n bytes no other client or round produces: neither zeroes nor
// random, so a misplaced block is visible.
func pattern(id, round, n int) []byte {
	b := make([]byte, n)
	x := uint32(id*2654435761) ^ uint32(round*40503) ^ 0x9e3779b9
	for i := range b {
		x ^= x << 13
		x ^= x >> 17
		x ^= x << 5
		b[i] = byte(x)
	}
	return b
}

// firstDifference is the first index where a and b differ.
func firstDifference(a, b []byte) int {
	for i := 0; i < len(a) && i < len(b); i++ {
		if a[i] != b[i] {
			return i
		}
	}
	return min(len(a), len(b))
}
