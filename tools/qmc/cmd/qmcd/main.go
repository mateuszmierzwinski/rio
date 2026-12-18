// Command qmcd is the board half of QMC: it reports a VisionFive 2's
// state to the Quokka Management Console over the network.
//
// It runs on the board as an ordinary static Go binary for linux/riscv64,
// loaded like any other user program. **It is not part of the kernel and
// is never shipped as one** — it reads /proc like anything else would, and
// the kernel neither knows nor cares that it exists.
//
// **It is unauthenticated and unencrypted.** Anyone who can reach the port
// can read everything it reports. That is acceptable only on a lab network
// with one board on it, which is where it is used today; ROADMAP.md §1
// says plainly what is required before it is acceptable anywhere else, and
// this program says so on its own start-up line so that nobody deploys it
// without being told.
//
// This file is the composition root (Rule 7.3): flags, the real
// filesystem, the real clock, the socket. Nothing else in the project
// names a concrete adapter.
package main

import (
	"flag"
	"fmt"
	"net"
	"os"
	"strings"
	"time"

	"mattmierzwinski.com/rio/tools/qmc/internal/adapters/procsource"
	"mattmierzwinski.com/rio/tools/qmc/internal/adapters/runtimesource"
	"mattmierzwinski.com/rio/tools/qmc/internal/api"
	"mattmierzwinski.com/rio/tools/qmc/internal/httpd"
	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
	"mattmierzwinski.com/rio/tools/qmc/internal/version"
)

var (
	addr    = flag.String("addr", ":"+proto.DefaultPort, "TCP address to listen on")
	name    = flag.String("name", "", "what to call this board (the kernel's hostname when empty)")
	thermal = flag.String("thermal", procsource.PathThermal, "the file the die temperature is read from")
	meminfo = flag.String("meminfo", procsource.PathMeminfo, "the file the memory figures are read from")
	stat    = flag.String("stat", procsource.PathStat, "the file the processor times are read from")
	ps      = flag.String("ps", procsource.PathProcesses, "the directory the process table is read from (one directory per pid)")
	timeout = flag.Duration("timeout", 5*time.Second, "how long one connection may take, read and write")
	once    = flag.Bool("once", false, "serve one connection and exit, for a scripted check")
	dump    = flag.Bool("print", false, "write one snapshot to standard output and exit")
	show    = flag.Bool("version", false, "print the version and exit")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "qmcd — the board daemon of the Quokka Management Console.\n")
		fmt.Fprintf(os.Stderr, "Reports CPU, memory, temperature and processes over HTTP as JSON:\n")
		fmt.Fprintf(os.Stderr, "    GET %s      every metric, or the reason it is unavailable\n", proto.PathMetrics)
		fmt.Fprintf(os.Stderr, "    GET %s       whether this daemon is up, and for how long\n\n", proto.PathHealth)
		fmt.Fprintf(os.Stderr, "THE API IS UNAUTHENTICATED AND UNENCRYPTED. Lab networks only.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *show {
		fmt.Println("qmcd", version.String())
		return
	}
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "qmcd:", err)
		os.Exit(1)
	}
}

// run builds the daemon and serves until the listener is closed.
func run() error {
	collector, err := collect()
	if err != nil {
		return err
	}
	if *dump {
		return writeSnapshot(collector)
	}
	listener, err := net.Listen("tcp", *addr)
	if err != nil {
		return err
	}
	announce()
	return serve(httpd.New(listener, api.New(collector, clock()), *timeout), listener)
}

// serve runs the daemon: every connection, or exactly one when -once was
// given — a scripted check wants the daemon to finish by itself rather
// than to be killed and leave the script guessing why.
func serve(service httpd.Service, listener net.Listener) error {
	if !*once {
		return service.Serve()
	}
	conn, err := listener.Accept()
	if err != nil {
		return err
	}
	service.ServeOne(conn)
	return service.Close()
}

// collect wires the sources into the collector.
//
// Every source is wired whether or not its file exists on this kernel. A
// source whose file is missing reports its own metrics as unavailable with
// the reason, which is the behaviour the board needs: /proc/meminfo and
// /proc/stat do not exist on minikern yet (ROADMAP.md §2), and a console
// that showed nothing about memory could not tell that from a console that
// had not been asked about it.
//
// The process table is wired the same way: on a kernel without
// /proc/ps/by-pid every snapshot says so in its processes note.
func collect() (metrics.Collector, error) {
	files := procsource.OSTree()
	inner, err := metrics.New(boardName(), clock(),
		runtimesource.New(runtimesource.GoRuntime()),
		procsource.Thermal(files, *thermal),
		procsource.Memory(files, *meminfo),
		procsource.CPU(files, *stat),
	)
	if err != nil {
		return nil, err
	}
	return metrics.WithProcesses(inner, procsource.Processes(files, *ps)), nil
}

// started is when this process began, which is the only clock the board
// has: it carries no real-time clock, so a wall-clock answer from it would
// be seconds since boot formatted as a date.
var started = time.Now()

// clock is the daemon's uptime as the core's Clock port.
func clock() metrics.Clock { return runtimesource.NewUptime(started) }

// boardName is what this board is called: the -name given, the kernel's
// hostname, or a plain admission that neither was available.
func boardName() string {
	if *name != "" {
		return *name
	}
	host, err := os.Hostname()
	if err != nil || strings.TrimSpace(host) == "" {
		return "unnamed board"
	}
	return host
}

// writeSnapshot prints one snapshot as the document a client would get. It
// is how the board itself can be asked what it would report, over the
// serial console, with nothing listening and no client involved.
func writeSnapshot(collector metrics.Collector) error {
	resp := api.New(collector, clock()).Handle(api.Request{Method: api.MethodGet, Path: proto.PathMetrics})
	_, err := fmt.Println(string(resp.Body))
	return err
}

// announce writes the start-up lines.
//
// They go to standard output, which on the board is the serial console, so
// they appear in the boot log and a harness can wait for them before a
// host tries to connect. The warning is here rather than only in the
// documentation because a daemon nobody meant to expose is exposed by
// somebody who did not read it.
func announce() {
	fmt.Printf("qmcd %s: serving %s and %s on %s\n", version.String(), proto.PathMetrics, proto.PathHealth, *addr)
	fmt.Printf("qmcd: WARNING: this API is unauthenticated and unencrypted; anyone who can reach %s can read this board\n", *addr)
	if *once {
		fmt.Println("qmcd: serving one connection and exiting")
	}
}
