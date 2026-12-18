// rc — QuokkaOS service control.
//
// Two kinds of subcommand, and the split is deliberate. enable, disable,
// mask and unmask only edit symlinks, so they work with init not running —
// which is what makes them usable from a rescue shell or an installer.
// start, stop, restart, status and list ask init over its socket, because
// only init knows what is running.
package main

import (
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rctools"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
)

var (
	etc       = flag.String("etc", "/etc", "where init.d, conf.d and runlevels live")
	sock      = flag.String("socket", control.SocketPath, "init's control socket")
	openrcRun = flag.String("openrc-run", "/sbin/openrc-run", "the program that runs service scripts")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s <command> [name] [level]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "QuokkaOS service control.\n\n")
		fmt.Fprintf(os.Stderr, "Without init running (symlinks only):\n")
		fmt.Fprintf(os.Stderr, "  enable <name> [level]   add to a runlevel (default: default)\n")
		fmt.Fprintf(os.Stderr, "  disable <name> [level]  remove from a runlevel\n")
		fmt.Fprintf(os.Stderr, "  mask <name>             forbid entirely, even as a dependency\n")
		fmt.Fprintf(os.Stderr, "  unmask <name>           allow again\n\n")
		fmt.Fprintf(os.Stderr, "Through init:\n")
		fmt.Fprintf(os.Stderr, "  start|stop|restart|status <name>\n")
		fmt.Fprintf(os.Stderr, "  list                    every service, its state and its PID\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() == 0 {
		flag.Usage()
		os.Exit(1)
	}
	root := rctools.Env{Etc: *etc}.Root()
	if err := dispatch(root, flag.Arg(0), flag.Args()[1:]); err != nil {
		fmt.Fprintf(os.Stderr, "rc: %v\n", err)
		os.Exit(1)
	}
	/* **Said so that the end of this program is observable.**
	 *
	 * On the board, `rc list` printed its whole table and then the machine
	 * went silent: init never reported the child's exit, so either rc was
	 * not finishing or its exit was not being seen. Those want opposite
	 * investigations, and one line distinguishes them. It goes to stderr so
	 * that a caller parsing the table is unaffected. */
	fmt.Fprintln(os.Stderr, "rc: done")
	/* **Exits explicitly rather than returning from main.**
	 *
	 * On the board, rc printed its table, printed this line, and then the
	 * parent's wait never returned — so the program was not finishing after
	 * `main` did. Returning from `main` lets the Go runtime do its own
	 * shutdown first; calling exit reaches the one syscall that matters.
	 * Whether that is the difference is the measurement this makes. */
	os.Exit(0)
}

// dispatch routes one command, which is the whole of rc's structure.
func dispatch(root runlevel.Root, command string, args []string) error {
	switch command {
	case "enable", "disable", "mask", "unmask":
		return links(root, command, args)
	case control.OpStart, control.OpStop, control.OpRestart, control.OpStatus:
		if len(args) == 0 {
			return fmt.Errorf("%s needs a service name", command)
		}
		return scriptCommand(args[0], command)
	case control.OpList:
		return ask(control.Request{Op: control.OpList})
	default:
		flag.Usage()
		return fmt.Errorf("unknown command %q", command)
	}
}

// scriptCommand runs a service script's command through openrc-run, as
// rc-service does: rc is a compatibility name for it once services are
// OpenRC scripts.
func scriptCommand(name, command string) error {
	if code := (rctools.Env{Etc: *etc, OpenrcRun: *openrcRun}).RunScript(name, []string{command}); code != 0 {
		return fmt.Errorf("%s %s: status %d", name, command, code)
	}
	return nil
}
