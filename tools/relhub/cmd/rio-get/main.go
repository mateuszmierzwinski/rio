// SPDX-License-Identifier: MIT

// Command rio-get installs and updates programs on a RIO machine from a
// release hub. The hub is not trusted: a program is installed only when a
// publisher key held on this machine signed exactly what was downloaded.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/signal"
	"runtime"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/hubhttp"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/installfs"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/keydir"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/sysclock"
	"mattmierzwinski.com/rio/tools/relhub/internal/client"
	"mattmierzwinski.com/rio/tools/relhub/internal/hubconf"
	"mattmierzwinski.com/rio/tools/relhub/internal/version"
)

var (
	conf    = flag.String("conf", hubconf.DefaultPath, "configuration file")
	force   = flag.Bool("force", false, "install even when the hub's version is not newer than the installed one")
	timeout = flag.Duration("timeout", hubhttp.DefaultOptions().Timeout, "how long one request to the hub may take, download included")
	show    = flag.Bool("version", false, "print rio-get's version and exit")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options] <command> [name...]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "rio-get — install and update programs from the RIO release hub.\n\n")
		fmt.Fprintf(os.Stderr, "Commands:\n")
		fmt.Fprintf(os.Stderr, "  list              programs on the hub and what is installed\n")
		fmt.Fprintf(os.Stderr, "  install <name>    install the newest release of a program\n")
		fmt.Fprintf(os.Stderr, "  update [name...]  update the named programs, or every installed one\n")
		fmt.Fprintf(os.Stderr, "  verify <name>     check an installed program against its signed record\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *show {
		fmt.Println("rio-get", version.String())
		return
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	err := run(ctx, flag.Args(), os.Stdout)
	if errors.Is(err, errUsage) {
		fmt.Fprintln(os.Stderr, "error:", err)
		flag.Usage()
		os.Exit(1)
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "rio-get:", err)
		os.Exit(1)
	}
}

// run checks the command line, wires the core and carries the command out.
func run(ctx context.Context, arguments []string, out io.Writer) error {
	if err := checkArguments(arguments); err != nil {
		return err
	}
	service, err := wire(*conf, *timeout)
	if err != nil {
		return err
	}
	return dispatch(ctx, service, arguments, *force, out)
}

// checkArguments refuses a command line before anything is read or fetched.
func checkArguments(arguments []string) error {
	if len(arguments) == 0 {
		return fmt.Errorf("%w: a command is required", errUsage)
	}
	names := len(arguments) - 1
	switch arguments[0] {
	case "list":
		return usageUnless(names == 0, "list takes no name")
	case "install", "verify":
		return usageUnless(names == 1, "install and verify take exactly one name")
	case "update":
		return nil
	}
	return fmt.Errorf("%w: unknown command", errUsage)
}

// usageUnless is a usage error with that reason, unless ok.
func usageUnless(ok bool, reason string) error {
	if ok {
		return nil
	}
	return fmt.Errorf("%w: %s", errUsage, reason)
}

// wire reads the configuration and builds the core over the real disk and
// the configured hub.
func wire(confPath string, limit time.Duration) (client.Service, error) {
	text, err := os.ReadFile(confPath) // #nosec G304 -- the operator's configuration file, named by a flag
	if err != nil {
		return nil, err
	}
	config, err := hubconf.Parse(text, hubconf.Defaults(runtime.GOARCH))
	if err != nil {
		return nil, err
	}
	ring, err := keydir.Load(config.Keys)
	if err != nil {
		return nil, err
	}
	options := hubhttp.DefaultOptions()
	options.Timeout = limit
	hub, err := hubhttp.NewHub(config.Hub, options)
	if err != nil {
		return nil, err
	}
	ports := client.Ports{Hub: hub, Ring: ring, Files: installfs.Programs(config.Root), State: installfs.State(config.State), Clock: sysclock.New()}
	return client.New(ports, config.Target), nil
}

// dispatch carries out a command whose arguments were already checked.
func dispatch(ctx context.Context, service client.Service, arguments []string, force bool, out io.Writer) error {
	names := arguments[1:]
	switch arguments[0] {
	case "list":
		return list(ctx, service, out)
	case "install":
		return one(out)(service.Install(ctx, names[0], force))
	case "verify":
		return one(out)(service.Verify(ctx, names[0]))
	}
	results, err := service.Update(ctx, names, force)
	return errors.Join(client.WriteResults(out, results), err)
}

// list prints what the hub offers and what is installed.
func list(ctx context.Context, service client.Service, out io.Writer) error {
	rows, err := service.List(ctx)
	if err != nil {
		return err
	}
	return client.WriteRows(out, rows)
}

// one prints a single program's result, or passes its error on.
func one(out io.Writer) func(client.Result, error) error {
	return func(result client.Result, err error) error {
		if err != nil {
			return err
		}
		return client.WriteResults(out, []client.Result{result})
	}
}
