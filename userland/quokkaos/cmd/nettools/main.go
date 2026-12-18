// nettools is QuokkaOS's ifconfig, route, netstat, arp and ping in one
// binary, chosen by the name it is run as: /bin/nettools with a link for
// each command, as busybox is installed. Run as nettools itself, the first
// argument names the command.
package main

import (
	"context"
	"flag"
	"fmt"
	"os"
	"os/signal"
	"path/filepath"
	"sort"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/netos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/nettools"
)

func main() {
	tools := nettools.New(netos.NewSystem(), netos.NewChanger(), netos.NewPinger(), netos.NewClock())
	name, args := filepath.Base(os.Args[0]), os.Args[1:]
	if _, ok := tools[name]; !ok && len(args) > 0 {
		name, args = args[0], args[1:]
	}
	tool, ok := tools[name]
	if !ok {
		usage(tools)
		os.Exit(2)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	status := tool.Run(ctx, args, os.Stdout, os.Stderr)
	stop()
	os.Exit(status)
}

// usage lists the commands. Each command's own options are read with the
// flag package inside it (nettools.New), and `<command> -h` prints them.
func usage(tools map[string]nettools.Tool) {
	names := make([]string, 0, len(tools))
	for n := range tools {
		names = append(names, n)
	}
	sort.Strings(names)
	fmt.Fprintf(os.Stderr, "Usage: nettools <command> [options]  (or run as the command's name)\n\n")
	fmt.Fprintf(os.Stderr, "Network tools: %v. `<command> -h` lists a command's options.\n", names)
	flag.PrintDefaults()
}
