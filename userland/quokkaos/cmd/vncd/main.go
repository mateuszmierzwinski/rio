// vncd serves the board's framebuffer to a VNC viewer, view only, behind
// VNC authentication. A QuokkaOS service.
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"net"
	"os"
	"os/signal"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/fbdev"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/inputarea"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/passfile"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

var (
	addr     = flag.String("addr", ":5900", "address to listen on")
	device   = flag.String("fb", "/dev/fb0", "framebuffer device to serve")
	passPath = flag.String("passfile", passfileDefault(), "file holding the VNC password, mode 0600")
	name     = flag.String("name", "minikern", "desktop name the viewer shows")
	input    = flag.Bool("input", false, "pass viewers' pointer and keys to displayd ("+inputarea.Device+"); view only without it")
)

// passfileDefault is $VNCD_PASSFILE when set — the board's command line
// passes a program no arguments, only `minikern.env` — else the
// service's own path.
func passfileDefault() string {
	if p := os.Getenv("VNCD_PASSFILE"); p != "" {
		return p
	}
	return "/etc/vncd/passwd"
}

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Serves the framebuffer over VNC, view only.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *passPath == "" {
		fmt.Fprintln(os.Stderr, "vncd: -passfile is required: the screen is not served without a password")
		flag.Usage()
		os.Exit(1)
	}
	secret := passfile.File{Path: *passPath}
	if pw, err := secret.Password(); err != nil || len(pw) == 0 {
		log.Fatalf("vncd: %s: no usable password (%v)", *passPath, err)
	} else {
		clear(pw)
	}
	fb, err := fbdev.Open(*device)
	if err != nil {
		log.Fatalf("vncd: %s: %v", *device, err)
	}
	defer func() { _ = fb.Close() }()
	sink, closeSink := inputSink()
	defer closeSink()
	if err := serve(fb, secret, sink); err != nil {
		log.Fatalf("vncd: %v", err)
	}
}

// inputSink is displayd's input ring when -input asks for it (nil: view
// only), and how to let go of it.
func inputSink() (rfb.InputSink, func()) {
	if !*input {
		return nil, func() {
			// view only: there is no ring to let go of
		}
	}
	s, err := inputarea.Open(inputarea.Device)
	if err != nil {
		log.Fatalf("vncd: %s: %v", inputarea.Device, err)
	}
	return s, func() { _ = s.Close() }
}

// serve listens and serves until SIGINT or SIGTERM.
func serve(fb rfb.FrameSource, secret rfb.Secret, sink rfb.InputSink) error {
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	l, err := net.Listen("tcp", *addr)
	if err != nil {
		return err
	}
	log.Printf("vncd: serving %s on %s", *device, l.Addr())
	return rfb.NewInteractiveServer(fb, secret, *name, rfb.DefaultLimits, sink).Serve(ctx, l)
}
