// openrc-run — runs an OpenRC service script. It is the interpreter named
// by a script's `#!/sbin/openrc-run` line, so the kernel runs
// `/sbin/openrc-run /etc/init.d/<name> <command> [args]`.
package main

import (
	"flag"
	"fmt"
	"os"
	"path/filepath"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rcstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/ready"
)

var root = flag.String("root", "/", "the file system root conf.d and the state directory are under (for image builders and tests)")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-root dir] /etc/init.d/<service> start|stop|restart|status|describe|<extra> [args]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Runs an OpenRC service script in QuokkaOS's shell.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() < 1 {
		flag.Usage()
		os.Exit(1)
	}
	script, err := filepath.Abs(flag.Arg(0))
	if err != nil {
		fmt.Fprintf(os.Stderr, "openrc-run: %v\n", err)
		os.Exit(1)
	}
	os.Exit(openrc.Run(openrc.Config{
		Root: *root, Script: script, Args: flag.Args()[1:], Environ: os.Environ(),
		Stdin: os.Stdin, Stdout: os.Stdout, Stderr: os.Stderr,
		Procs: shellos.Procs{}, FS: shellos.FS{}, Signals: shellos.Signals{},
		Prober: ready.NetProber{Exists: exists}, Now: time.Now, Sleep: time.Sleep,
		State: rcstate.Dir{Path: filepath.Join(*root, "run", "openrc")}, Paths: rcstate.Paths{},
	}))
}

// exists reports whether a path exists, for ready_file.
func exists(p string) bool {
	_, err := os.Stat(p)
	return err == nil
}
