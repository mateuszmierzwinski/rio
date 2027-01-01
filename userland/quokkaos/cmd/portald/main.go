// portald is the welcome page of RIO's hotspot (plan E4.35; Matt,
// 2026-12-31: "add also auth options using WPA2 and Captive portal. Make
// captive portal RIO branded with logotypes etc.").
//
// When the kernel's gate is on (/proc/net/portal), guests of the gated
// interface reach nothing but this computer. They are given it as their
// name service, which answers every name with the welcome page's address,
// so a guest's first page is RIO's; pressing Connect there lets that guest
// through. Nobody who is not a guest is answered, by either door.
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
)

var (
	gateFile  = flag.String("gate", "/proc/net/portal", "the kernel's gate: read for how it stands, written to let a guest through")
	pageAt    = flag.String("http", ":80", "where the welcome page is served")
	namesAt   = flag.String("names", ":53", "where guests' name queries are answered")
	resolvAt  = flag.String("resolv", "/etc/resolv.conf", "the network's own name service, for guests who are through")
	wordsFile = flag.String("words", "/etc/rio/portal.txt", "the owner's own words for the page (plain text; the page has its own when the file is not there)")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "The welcome page of RIO's hotspot, and the name service that leads guests to it.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 {
		flag.Usage()
		os.Exit(1)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if err := run(ctx); err != nil {
		log.Fatalf("portald: %v", err)
	}
}

// run wires the two doors and serves until the context ends.
func run(ctx context.Context) error {
	logger := log.New(os.Stderr, "portald: ", log.LstdFlags)
	g := procGate{path: *gateFile}
	socket, err := net.ListenPacket("udp", *namesAt)
	if err != nil {
		return err
	}
	go newNames(g, fileResolver{resolvConf: *resolvAt, gate: g}, logger).serve(ctx, socket) // ends with the context
	gin.SetMode(gin.ReleaseMode)
	router := gin.New()
	router.Use(gin.Recovery())
	newController(g, fileWords{path: *wordsFile}.Read).plug(router)
	return serve(ctx, &http.Server{Addr: *pageAt, Handler: router, ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout: 10 * time.Second, WriteTimeout: 10 * time.Second, MaxHeaderBytes: 8 << 10})
}

// serve answers until the context ends, then lets requests in hand finish for a moment.
func serve(ctx context.Context, server *http.Server) error {
	failed := make(chan error, 1) // room for the one error, so the goroutine never waits on a reader that left
	go func() { failed <- server.ListenAndServe() }()
	log.Printf("portald: the welcome page is served on %s", server.Addr)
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
