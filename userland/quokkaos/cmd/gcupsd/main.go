// gcupsd is RIO's print service (plan E5.7; Matt, 2026-12-31: "Port CUPS
// to Golang and make it system service with proper drivers for IPP
// printers. We need to support CUPS drivers but without dragging
// C-oriented unix server. Make it 'gcupsd'").
//
// It keeps the printers and the jobs, answers programs in IPP on the
// machine's own address as CUPS does (so lp, lpstat and lpadmin are small
// tools that speak IPP to it), and sends each job to its printer in a
// format the printer takes.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/printing"
)

var (
	listen   = flag.String("listen", "127.0.0.1:631", "address programs reach the service at; a loopback address")
	printers = flag.String("printers", "/etc/rio/printers.conf", "the file the printers are kept in")
	spool    = flag.String("spool", "/var/spool/gcups", "the directory waiting documents are kept in")
	token    = flag.String("token", "/run/gcups/admin", "the file the administrator's word is written to")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "RIO's print service: printers, jobs, and IPP for programs on this machine.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

// loopbackOnly refuses an address other machines could reach: printing is
// offered to this machine's programs, not to the network.
func loopbackOnly(address string) error {
	host, _, err := net.SplitHostPort(address)
	if err != nil {
		return err
	}
	if ip := net.ParseIP(host); ip == nil || !ip.IsLoopback() {
		return fmt.Errorf("-listen %s: not a loopback address", address)
	}
	return nil
}

func main() {
	flag.Parse()
	if err := loopbackOnly(*listen); err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		flag.Usage()
		os.Exit(1)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if err := run(ctx); err != nil {
		log.Fatalf("gcupsd: %v", err)
	}
}

// run wires the service and serves until the context ends.
func run(ctx context.Context) error {
	service, err := printing.New(printing.Parts{
		Transport: newTransport(), Store: fileStore{path: *printers}, Spool: dirSpool{dir: *spool},
		Clock: wallClock{}, Drivers: printing.Drivers(),
	})
	if err != nil {
		return err
	}
	tokens, err := newFileToken(*token)
	if err != nil {
		return err
	}
	gin.SetMode(gin.ReleaseMode)
	router := gin.New()
	router.Use(gin.Recovery())
	newController(operationsOf(service), tokens).plug(router)
	go service.Run(ctx) // the one worker: ends with the context
	return serve(ctx, &http.Server{Addr: *listen, Handler: router, ReadHeaderTimeout: 10 * time.Second})
}

// serve answers until the context ends, then lets requests in hand finish for a moment.
func serve(ctx context.Context, server *http.Server) error {
	failed := make(chan error, 1) // room for the one error, so the goroutine never waits on a reader that left
	go func() { failed <- server.ListenAndServe() }()
	log.Printf("gcupsd: serving IPP on %s", server.Addr)
	select {
	case err := <-failed:
		return err
	case <-ctx.Done():
	}
	closing, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	if err := server.Shutdown(closing); err != nil && !errors.Is(err, http.ErrServerClosed) {
		return err
	}
	return nil
}
