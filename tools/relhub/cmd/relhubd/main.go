// SPDX-License-Identifier: MIT

// Command relhubd is the RIO release hub: it stores signed releases of
// programs, shows them on a page, and serves them to rio-get. It signs
// nothing and holds no private key; see ../../README.md for the trust model.
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/diskstore"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/keydir"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/sysclock"
	"mattmierzwinski.com/rio/tools/relhub/internal/api"
	"mattmierzwinski.com/rio/tools/relhub/internal/hub"
	"mattmierzwinski.com/rio/tools/relhub/internal/keys"
	"mattmierzwinski.com/rio/tools/relhub/internal/version"
)

// tokenVariable is the environment variable the publish token is read from
// at start (the unit's EnvironmentFile sets it). It is never a flag: a flag
// is visible to every user of the machine in the process list.
const tokenVariable = "RELHUB_TOKEN" // #nosec G101 -- the name of an environment variable, not a credential

// shutdownGrace is how long requests in flight get when the hub is stopped.
const shutdownGrace = 10 * time.Second

var (
	addr    = flag.String("addr", "127.0.0.1:8140", "address to listen on; loopback unless the hub is served without nginx")
	data    = flag.String("data", "", "directory the releases are stored in (required)")
	keysDir = flag.String("keys", "", "directory of trusted publisher public keys, *.pub (required)")
	allow   = flag.String("allow", "", "networks served besides this machine, as CIDRs separated by commas; empty serves every caller")
	maxSize = flag.Int64("max-size", hub.DefaultMaxArtifact, "largest artifact accepted, in bytes")
	upload  = flag.Duration("upload-timeout", api.DefaultLimits().Read, "how long one request, an upload included, may take to arrive")
	show    = flag.Bool("version", false, "print the version and exit")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s -data <dir> -keys <dir> [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "relhubd — the RIO release hub: a page of programs, an index for rio-get,\n")
		fmt.Fprintf(os.Stderr, "and a publish form for relsign. The publish token is read from $%s.\n\n", tokenVariable)
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *show {
		fmt.Println("relhubd", version.String())
		return
	}
	chosen, err := fromFlags()
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		flag.Usage()
		os.Exit(1)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if err := run(ctx, chosen, log.New(os.Stderr, "", log.LstdFlags)); err != nil {
		fmt.Fprintln(os.Stderr, "relhubd:", err)
		os.Exit(1)
	}
}

// fromFlags validates the flags and gathers them (Rule 21.2).
func fromFlags() (settings, error) {
	if *data == "" || *keysDir == "" || *maxSize <= 0 {
		return settings{}, errRequired
	}
	limits := api.DefaultLimits()
	limits.Read = *upload
	return settings{addr: *addr, data: *data, keys: *keysDir, allow: *allow, maxSize: *maxSize, limits: limits}, nil
}

// run builds the hub and serves it until ctx ends.
func run(ctx context.Context, chosen settings, logger *log.Logger) error {
	token := takeToken()
	handler, err := build(chosen, token, logger)
	keys.Zero(token)
	if err != nil {
		return err
	}
	listener, err := net.Listen("tcp", chosen.addr)
	if err != nil {
		return err
	}
	logger.Printf("relhubd %s: serving %s on http://%s/", version.String(), chosen.data, listener.Addr())
	return serve(ctx, listener, handler, chosen.limits)
}

// takeToken reads the publish token and removes it from the environment, so
// it is not inherited or left readable in the process's environment block.
// The caller zeroes the bytes once the gate is built.
func takeToken() []byte {
	token := []byte(os.Getenv(tokenVariable))
	_ = os.Unsetenv(tokenVariable)
	return token
}

// build wires the adapters into the core and the core into the controller.
func build(chosen settings, token []byte, logger notice) (http.Handler, error) {
	allowed, err := api.ParseAllowed(chosen.allow)
	if err != nil {
		return nil, err
	}
	ring, err := keydir.Load(chosen.keys)
	if err != nil {
		return nil, err
	}
	store, err := diskstore.New(chosen.data)
	if err != nil {
		return nil, err
	}
	gate, err := api.NewTokenGate(token)
	if err != nil {
		return nil, err
	}
	logger.Printf("relhubd: %d trusted publisher key(s); publishing enabled: %v", ring.Len(), gate.Enabled() && ring.Len() > 0)
	service := hub.New(store, ring, sysclock.New(), chosen.maxSize)
	return api.New(service, gate, logger, api.Config{MaxArtifact: chosen.maxSize, Allowed: allowed}), nil
}

// serve answers on listener until ctx ends, then lets requests in flight
// finish.
//
// It starts one goroutine, which runs the server's accept loop. It ends when
// the server is shut down (here, when ctx ends) or fails, and it reports
// through failed, which is buffered so that the goroutine can always finish.
func serve(ctx context.Context, listener net.Listener, handler http.Handler, limits api.Limits) error {
	server := api.Server(handler, limits)
	failed := make(chan error, 1) // 1: the accept loop's one result is never left blocked on a reader that has gone
	go func() { failed <- server.Serve(listener) }()
	select {
	case err := <-failed:
		return err
	case <-ctx.Done():
		grace, cancel := context.WithTimeout(context.WithoutCancel(ctx), shutdownGrace)
		defer cancel()
		return server.Shutdown(grace)
	}
}
