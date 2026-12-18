// fssd is the QuokkaOS file storage server: shares on the board's drives
// over HTTP (the panel), FTP, TFTP, S3 and WebDAV, administered from a web
// panel. This is the composition root: flags, wiring, start and shutdown.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"log/slog"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strconv"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/adapters/volumes"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/compose"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/web"
)

var (
	stateDir    = flag.String("state", "/var/lib/fssd", "state directory (config.json, uploads.json, seal.key)")
	panelAddr   = flag.String("panel", ":8070", "web panel listen address")
	listenIP    = flag.String("listen", "", "IP address the protocol servers bind (empty: every address)")
	volumesPath = flag.String("volumes", "/proc/volumes", "minikern's volume list; when absent fssd runs in development host mode")
	mountinfo   = flag.String("mountinfo", "/proc/self/mountinfo", "mount table listed in development host mode")
	volumesRoot = flag.String("volumes-root", "/volumes", "directory drives are mounted under")
	maxPut      = flag.Int64("max-put", 64<<30, "largest single PUT /files upload in bytes")
	showVersion = flag.Bool("version", false, "print the version and exit")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "fssd — the QuokkaOS file storage server (panel, FTP, TFTP, S3, WebDAV).\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *showVersion {
		fmt.Println("fssd " + version())
		return
	}
	port, err := panelPort(*panelAddr)
	if err != nil || (*listenIP != "" && net.ParseIP(*listenIP) == nil) {
		fmt.Fprintln(os.Stderr, "error: -panel must be [host]:port and -listen an IP address")
		flag.Usage()
		os.Exit(2)
	}
	log := slog.New(slog.NewTextHandler(os.Stderr, nil))
	if err := run(log, port); err != nil {
		log.Error("fssd stopped", "reason", err.Error())
		os.Exit(1)
	}
}

// panelPort is the port of a listen address.
func panelPort(addr string) (int, error) {
	_, p, err := net.SplitHostPort(addr)
	if err != nil {
		return 0, err
	}
	return strconv.Atoi(p)
}

// run builds fssd, serves until SIGTERM or SIGINT, then shuts down: the
// panel first (in-flight requests get 5 s), then every protocol server.
func run(log *slog.Logger, port int) error {
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	st, err := compose.Build(ctx, compose.Options{
		StateDir: *stateDir, Volumes: systemVolumes(log), VolumesRoot: *volumesRoot, PanelPort: port,
		Plugins: plugins{ip: *listenIP}, Web: web.FS(), Log: log, MaxPut: *maxPut,
	})
	if err != nil {
		return err
	}
	ln, err := net.Listen("tcp", *panelAddr)
	if err != nil {
		return err
	}
	log.Info("fssd starting", "version", version(), "panel", *panelAddr, "state", *stateDir)
	wait := compose.Start(ctx, st, log)
	defer func() { st.Supervisor.Stop(); wait() }()
	return serve(ctx, compose.PanelServer(st.Handler), ln)
}

// systemVolumes is minikern's /proc/volumes when it exists, otherwise the
// development host's mounts (listed, never mounted).
func systemVolumes(log *slog.Logger) drives.Volumes {
	if _, err := os.Stat(*volumesPath); err == nil {
		return volumes.NewMinikern(*volumesPath)
	}
	log.Warn("no volume list: development host mode, drives are listed but never mounted")
	return volumes.NewHost(*mountinfo)
}

// serve runs srv on ln until ctx ends, then shuts it down.
func serve(ctx context.Context, srv *http.Server, ln net.Listener) error {
	errs := make(chan error, 1) // Serve's one result; buffered so it never blocks
	go func() { errs <- srv.Serve(ln) }()
	select {
	case err := <-errs:
		return err
	case <-ctx.Done():
		shutdown, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		if err := srv.Shutdown(shutdown); err != nil && !errors.Is(err, http.ErrServerClosed) {
			return err
		}
		return nil
	}
}
