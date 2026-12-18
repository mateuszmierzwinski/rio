// boardfsd serves the board's filesystem over TCP.
//
// It runs on the VisionFive 2 as an ordinary static Go binary, loaded like
// any other user program. **It is not part of the kernel and is never
// shipped as one** — it is a test instrument, and an instrument that needed
// the thing it measures to be changed for its benefit would not be one.
//
// It answers PING without touching the filesystem at all, deliberately:
// when the filesystem is what is under suspicion, "is the board reachable
// and is the service up" has to be answerable separately.
package main

import (
	"flag"
	"fmt"
	"net"
	"os"
	"time"

	"mattmierzwinski.com/rio/tools/boardfs/internal/fsadapter"
	"mattmierzwinski.com/rio/tools/boardfs/internal/service"
)

var (
	addr   = flag.String("addr", ":9900", "TCP address to listen on")
	root   = flag.String("root", "/", "the directory served; nothing above it is reachable")
	digest = flag.Bool("digest", false, "hash files for STAT (costs a full read each)")
	once   = flag.Bool("once", false, "serve one connection and exit, for a scripted check")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Serves a filesystem over the boardfs protocol.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

// uptime is the Clock port: nanoseconds since this process started, which is
// all PING needs and does not require a wall clock — the board has no RTC.
type uptime struct{ started time.Time }

func (u uptime) UptimeNanos() int64 { return time.Since(u.started).Nanoseconds() }

func main() {
	flag.Parse()
	svc := service.New(fsadapter.New(*root, *digest), uptime{started: time.Now()})
	listener, err := net.Listen("tcp", *addr)
	if err != nil {
		fmt.Fprintf(os.Stderr, "boardfsd: cannot listen on %s: %v\n", *addr, err)
		os.Exit(1)
	}
	/* Announced on stdout, which on the board is the serial console — so the
	 * line appears in the boot log and the harness can wait for it before
	 * the host tries to connect. */
	fmt.Printf("boardfsd: serving %s on %s\n", *root, *addr)
	for {
		conn, err := listener.Accept()
		if err != nil {
			fmt.Fprintf(os.Stderr, "boardfsd: accept: %v\n", err)
			continue
		}
		/* **One connection at a time, on purpose.** Concurrency would need
		 * the kernel's thread support to be sound under load, which is a
		 * separate thing to trust; this tool exists to answer questions
		 * about the board, so it should add as few of its own as possible. */
		if err := svc.Serve(conn); err != nil {
			fmt.Fprintf(os.Stderr, "boardfsd: %v\n", err)
		}
		_ = conn.Close()
		if *once {
			return
		}
	}
}
