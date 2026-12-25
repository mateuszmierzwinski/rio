// statsd serves a page of the board's state — processor, memory, mounts,
// processes — read from minikern's /proc and /sys. A QuokkaOS service.
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/procfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/sysarea"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

var (
	addr  = flag.String("addr", ":8080", "HTTP address to listen on")
	every = flag.Duration("every", 2*time.Second, "how often the board's state is sampled")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Serves the board's state as a web page.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	gin.SetMode(gin.ReleaseMode)
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	samples := newSampler(newSource())
	go samples.run(ctx, *every) // ends with ctx
	r, err := newRouter(samples)
	if err != nil {
		log.Fatalf("statsd: %v", err)
	}
	log.Printf("statsd: serving on %s", *addr)
	if err := serve(ctx, newServer(*addr, r)); err != nil {
		log.Fatalf("statsd: %v", err)
	}
}

// newSource is where snapshots come from: the kernel's system-information
// area, a copy of memory a sample, or /proc's files on a kernel without it.
func newSource() Snapshotter {
	area, err := sysarea.Open(sysarea.Path)
	if err != nil {
		log.Printf("statsd: no %s (%v); reading /proc", sysarea.Path, err)
		return stats.New(procfs.Files{})
	}
	return stats.NewFromArea(area)
}

// newServer bounds how long a client may take, so a slow or idle one
// cannot hold a connection (and a goroutine) for ever.
func newServer(addr string, h http.Handler) *http.Server {
	return &http.Server{
		Addr:              addr,
		Handler:           h,
		ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout:       10 * time.Second,
		WriteTimeout:      10 * time.Second,
		IdleTimeout:       60 * time.Second,
		MaxHeaderBytes:    8 << 10,
	}
}

// serve runs srv until ctx ends, then shuts it down.
func serve(ctx context.Context, srv *http.Server) error {
	errs := make(chan error, 1) // ListenAndServe's one result; buffered so it never blocks
	go func() { errs <- srv.ListenAndServe() }()
	select {
	case err := <-errs:
		return err
	case <-ctx.Done():
		shutdown, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		return srv.Shutdown(shutdown)
	}
}
