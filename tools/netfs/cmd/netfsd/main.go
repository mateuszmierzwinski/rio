// netfsd exports a directory to minikern, so the board can run programs and
// init systems straight off this workstation. The kernel speaks the framed
// protobuf transport on -addr; gRPC clients use -grpc.
package main

import (
	"bufio"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"os"
	"time"

	"google.golang.org/grpc"
	"google.golang.org/grpc/keepalive"

	"mattmierzwinski.com/rio/tools/netfs/internal/fsadapter"
	"mattmierzwinski.com/rio/tools/netfs/internal/proto"
	"mattmierzwinski.com/rio/tools/netfs/internal/service"
	pb "mattmierzwinski.com/rio/tools/netfs/proto/netfspb"
)

var (
	addr     = flag.String("addr", "192.168.86.119:8081", "framed-protobuf listen address (the kernel's)")
	grpcAddr = flag.String("grpc", "", "gRPC listen address (off when empty)")
	dir      = flag.String("dir", "", "directory to export (required)")
	verbose  = flag.Bool("v", false, "log every request")
	allow    = flag.String("allow", "", "comma-separated client addresses/prefixes (empty: anyone — the protocol has no authentication)")
	readOnly = flag.Bool("readonly", false, "refuse every operation that changes the tree")
	maxConns = flag.Int("max-conns", 64, "most connections open at once, per transport")
	idle     = flag.Duration("idle", 10*time.Minute, "close a connection idle this long")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s -dir <path> [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Exports a directory to minikern over netfs.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	log.SetFlags(log.LstdFlags | log.Lmicroseconds) // request timing is what -v is for
	if *dir == "" {
		flag.Usage()
		os.Exit(1)
	}
	allowed, err := parseAllow(*allow)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		flag.Usage()
		os.Exit(1)
	}
	if len(allowed) == 0 {
		log.Printf("netfsd: WARNING: no -allow given; anyone who can reach the port can read%s %s",
			map[bool]string{false: " and write", true: ""}[*readOnly], *dir)
	}
	store, err := fsadapter.Open(*dir)
	if err != nil {
		log.Fatalf("netfsd: %v", err)
	}
	defer store.Close()
	policy := service.DefaultPolicy()
	policy.ReadOnly = *readOnly
	svc := service.New(store, policy)
	if *grpcAddr != "" {
		go serveGRPC(svc, allowed)
	}
	serveFramed(svc, allowed)
}

// listen opens addr behind the allowlist and the connection limit.
func listen(addr string, allowed allowlist) net.Listener {
	ln, err := net.Listen("tcp", addr)
	if err != nil {
		log.Fatalf("netfsd: %v", err)
	}
	return guard(ln, allowed, *maxConns)
}

// serveGRPC runs the NetFS gRPC service until the process exits.
func serveGRPC(svc *service.Service, allowed allowlist) {
	ln := listen(*grpcAddr, allowed)
	s := grpc.NewServer(
		grpc.MaxRecvMsgSize(service.MaxIO+4096), // one WRITE and its path
		grpc.MaxConcurrentStreams(16),
		grpc.ConnectionTimeout(10*time.Second),
		grpc.KeepaliveParams(keepalive.ServerParameters{MaxConnectionIdle: *idle}),
	)
	pb.RegisterNetFSServer(s, svc)
	log.Printf("netfsd: gRPC on %s", *grpcAddr)
	log.Fatal(s.Serve(ln))
}

// serveFramed accepts kernel connections, one goroutine each, for ever.
// Each connection's goroutine ends when its client closes or idles out;
// the guarded listener bounds how many run at once.
func serveFramed(svc service.Answerer, allowed allowlist) {
	ln := listen(*addr, allowed)
	log.Printf("netfsd: exporting %s on %s", *dir, *addr)
	for {
		c, err := ln.Accept()
		if err != nil {
			log.Fatalf("netfsd: accept: %v", err)
		}
		go serve(c, svc)
	}
}

// serve answers one connection's requests in order until it closes or
// sends a malformed frame. It owns c and closes it on return.
func serve(c net.Conn, svc service.Answerer) {
	defer c.Close()
	log.Printf("netfsd: %s connected", c.RemoteAddr())
	r := bufio.NewReader(c)
	for {
		_ = c.SetDeadline(time.Now().Add(*idle))
		req, err := proto.ReadRequest(r)
		if err != nil {
			if !errors.Is(err, io.EOF) {
				log.Printf("netfsd: %s: %v", c.RemoteAddr(), err)
			}
			return
		}
		resp := svc.Answer(req)
		if *verbose {
			log.Printf("netfsd: %v %q off %d len %d -> %d", req.GetOp(), req.GetPath(),
				req.GetOffset(), req.GetLength(), resp.GetStatus())
		}
		if err := proto.WriteResponse(c, resp); err != nil {
			return
		}
	}
}
