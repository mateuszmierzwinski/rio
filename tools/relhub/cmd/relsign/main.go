// SPDX-License-Identifier: MIT

// Command relsign is the publisher's tool of the RIO release hub: it makes
// the signing key, signs a release, and publishes it. The private key is
// read from its file for the one signature and zeroed; it is never printed.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/signal"
	"syscall"

	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/hubhttp"
	"mattmierzwinski.com/rio/tools/relhub/internal/adapters/localfiles"
	"mattmierzwinski.com/rio/tools/relhub/internal/publisher"
	"mattmierzwinski.com/rio/tools/relhub/internal/version"
)

var show = flag.Bool("version", false, "print relsign's version and exit")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s <command> [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "relsign — sign and publish programs for the RIO release hub.\n\n")
		fmt.Fprintf(os.Stderr, "Commands:\n")
		fmt.Fprintf(os.Stderr, "  keygen  -out <dir>\n")
		fmt.Fprintf(os.Stderr, "  sign    -key <file> -name <n> -version <M.m.b> -file <artifact> [-target riscv64] [-description <text>]\n")
		fmt.Fprintf(os.Stderr, "  publish -hub <url> -token-file <file> and everything sign takes\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *show {
		fmt.Println("relsign", version.String())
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
		fmt.Fprintln(os.Stderr, "relsign:", err)
		os.Exit(1)
	}
}

// run carries out one command.
func run(ctx context.Context, arguments []string, out io.Writer) error {
	if len(arguments) == 0 {
		return fmt.Errorf("%w: a command is required", errUsage)
	}
	switch command, rest := arguments[0], arguments[1:]; command {
	case "keygen":
		return keygen(rest, out)
	case "sign":
		return sign(rest, out)
	case "publish":
		return publish(ctx, rest, out)
	}
	return fmt.Errorf("%w: unknown command", errUsage)
}

// core is the publisher's core over the real disk and, when publishing, a hub.
func core(uploader publisher.Uploader) publisher.Service {
	return publisher.New(publisher.Ports{
		Secrets:   localfiles.Secrets(),
		KeyWriter: localfiles.KeyWriter(),
		Artifacts: localfiles.Artifacts(),
		Uploader:  uploader,
	})
}

// commandFlags is a flag set for one command; its errors come back to run
// instead of ending the program.
func commandFlags(name string) *flag.FlagSet {
	set := flag.NewFlagSet(name, flag.ContinueOnError)
	set.SetOutput(io.Discard)
	return set
}

// parse reads a command's flags; anything wrong, or left over, is a usage error.
func parse(set *flag.FlagSet, arguments []string) error {
	if err := set.Parse(arguments); err != nil {
		return fmt.Errorf("%w: %s: %v", errUsage, set.Name(), err)
	}
	if set.NArg() > 0 {
		return fmt.Errorf("%w: %s takes options only", errUsage, set.Name())
	}
	return nil
}

// keygen is `relsign keygen -out <dir>`.
func keygen(arguments []string, out io.Writer) error {
	set := commandFlags("keygen")
	dir := set.String("out", "", "directory to write the key pair into (required)")
	if err := parse(set, arguments); err != nil {
		return err
	}
	if *dir == "" {
		return fmt.Errorf("%w: keygen needs -out", errUsage)
	}
	pair, err := core(nil).Keygen(*dir)
	if err != nil {
		return err
	}
	return publisher.WriteKeyPair(out, pair)
}

// releaseFlags declares the flags that describe a release.
func releaseFlags(set *flag.FlagSet) *releaseOptions {
	options := &releaseOptions{key: set.String("key", "", "private key file, mode 0600 (required)")}
	set.StringVar(&options.request.Name, "name", "", "program name (required)")
	set.StringVar(&options.request.Version, "version", "", "release version, MAJOR.MINOR.BUILD (required)")
	set.StringVar(&options.request.Target, "target", "riscv64", "architecture the artifact is built for")
	set.StringVar(&options.request.File, "file", "", "the artifact (required)")
	set.StringVar(&options.request.Description, "description", "", "one line about the program, shown on the release page")
	return options
}

// complete reports whether every required release flag was given.
func (o *releaseOptions) complete() bool {
	return *o.key != "" && o.request.Name != "" && o.request.Version != "" && o.request.File != ""
}

// sign is `relsign sign …`: it prints the manifest and its signature.
func sign(arguments []string, out io.Writer) error {
	set := commandFlags("sign")
	options := releaseFlags(set)
	if err := parse(set, arguments); err != nil {
		return err
	}
	if !options.complete() {
		return fmt.Errorf("%w: sign needs -key, -name, -version and -file", errUsage)
	}
	release, err := core(nil).Sign(*options.key, options.request)
	if err != nil {
		return err
	}
	return publisher.WriteRelease(out, release)
}

// publish is `relsign publish …`: sign, then upload.
func publish(ctx context.Context, arguments []string, out io.Writer) error {
	set := commandFlags("publish")
	options := releaseFlags(set)
	hub := set.String("hub", "", "the hub's URL (required)")
	tokenFile := set.String("token-file", "", "file holding the publish token, mode 0600 (required)")
	if err := parse(set, arguments); err != nil {
		return err
	}
	if !options.complete() || *hub == "" || *tokenFile == "" {
		return fmt.Errorf("%w: publish needs -hub, -token-file, -key, -name, -version and -file", errUsage)
	}
	uploader, err := hubhttp.NewUploader(*hub, hubhttp.DefaultOptions())
	if err != nil {
		return err
	}
	release, err := core(uploader).Publish(ctx, *options.key, *tokenFile, options.request)
	if err != nil {
		return err
	}
	return publisher.WriteRelease(out, release)
}
