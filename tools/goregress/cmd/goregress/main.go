// Command goregress is RIO's Go regression suite (plan B6): it checks that
// everything that worked on the board before tracks B, K and C began still
// works — the OpenRC services, their ports, every Go program's health path and
// a scripted NanoG edit — and writes a JSON result with an exit code.
//
// Exit status: 0 every check passed; 1 a check failed; 2 the board could not
// be reached (or not booted), or the command line is wrong.
package main

import (
	"context"
	"flag"
	"fmt"
	"os"
	"path/filepath"
	"time"

	"mattmierzwinski.com/rio/tools/goregress/internal/adapters/bridge"
	"mattmierzwinski.com/rio/tools/goregress/internal/adapters/httpprobe"
	"mattmierzwinski.com/rio/tools/goregress/internal/adapters/sshboard"
	"mattmierzwinski.com/rio/tools/goregress/internal/adapters/sysclock"
	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

var (
	board      = flag.String("board", "192.168.86.20", "the board's address")
	sshPort    = flag.Int("ssh-port", 22, "the board's sshd port")
	user       = flag.String("user", "root", "the login on the board")
	key        = flag.String("key", defaultHome(".ssh/id_ed25519"), "private key for the login")
	knownHosts = flag.String("known-hosts", defaultHome(".ssh/known_hosts"), "known_hosts holding the board's host key")
	boot       = flag.Bool("boot", false, "power-cycle the board through the bridge first and wait for it (B6.2)")
	relay      = flag.String("relay", "192.168.86.29:4242", "the bridge's control port (with -boot)")
	timeout    = flag.Duration("ready-timeout", 4*time.Minute, "how long to wait for SSH and every service")
	jsonOut    = flag.String("json", "", "write the JSON result here (\"\" = none)")
	nanogPath  = flag.String("nanog-file", "/tmp/goregress-nanog.txt", "scratch file the NanoG check edits on the board")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "RIO's Go regression suite: checks the board still runs what it ran (plan B6).\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 || *board == "" {
		flag.Usage()
		os.Exit(2)
	}
	if !regress.ValidScratchPath(*nanogPath) {
		fmt.Fprintln(os.Stderr, "goregress: -nanog-file must be an absolute path of letters, digits and ._-/ (it goes into shell commands on the board)")
		os.Exit(2)
	}
	os.Exit(run(context.Background()))
}

// run wires the suite, runs it and reports; it returns the exit status.
func run(ctx context.Context) int {
	suite := regress.NewSuite(deps(), regress.DefaultBaseline(), *board, *nanogPath)
	report, err := suite.Run(ctx, regress.RunOptions{Board: *board, Boot: *boot, ReadyTimeout: *timeout})
	if err != nil {
		fmt.Fprintln(os.Stderr, "goregress:", err)
		return 2
	}
	_ = regress.WriteSummary(os.Stdout, report)
	if err := writeJSON(report); err != nil {
		fmt.Fprintln(os.Stderr, "goregress:", err)
		return 2
	}
	if !report.Pass {
		return 1
	}
	return 0
}

// deps is the composition root: concrete adapters behind the core's ports.
func deps() regress.Deps {
	d := regress.Deps{
		Board: sshboard.New(sshboard.Config{
			Addr:       fmt.Sprintf("%s:%d", *board, *sshPort),
			User:       *user,
			KeyPath:    *key,
			KnownHosts: *knownHosts,
		}),
		Prober: httpprobe.New(),
		Clock:  sysclock.New(),
	}
	if *boot {
		d.Power = bridge.New(*relay)
	}
	return d
}

// writeJSON writes the report to -json, when given.
func writeJSON(report regress.Report) error {
	if *jsonOut == "" {
		return nil
	}
	f, err := os.Create(*jsonOut)
	if err != nil {
		return err
	}
	if err := regress.WriteJSON(f, report); err != nil {
		_ = f.Close()
		return err
	}
	return f.Close() // a write that fails only at close is still a lost result
}

// defaultHome is rel under the user's home, or rel itself without one.
func defaultHome(rel string) string {
	home, err := os.UserHomeDir()
	if err != nil {
		return rel
	}
	return filepath.Join(home, rel)
}
