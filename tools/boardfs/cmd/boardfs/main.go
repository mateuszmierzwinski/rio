// boardfs talks to boardfsd on the VisionFive 2 from this workstation.
//
//	boardfs -addr 192.168.86.247:9900 ping
//	boardfs -addr ... ls /
//	boardfs -addr ... stat /var
//	boardfs -addr ... get /var/log/kernel.0.log out.log
//	boardfs -addr ... put ./init /init
//	boardfs -addr ... mkdir /var/log
//	boardfs -addr ... rm /w1
package main

import (
	"bufio"
	"flag"
	"fmt"
	"io"
	"net"
	"os"
	"strconv"
	"time"

	"mattmierzwinski.com/rio/tools/boardfs/internal/proto"
)

var (
	addr    = flag.String("addr", "192.168.86.247:9900", "the board's boardfsd address")
	timeout = flag.Duration("timeout", 20*time.Second, "how long to wait on the board")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options] <command> [arguments]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Commands: ping | ls <path> | stat <path> |\n")
		fmt.Fprintf(os.Stderr, "          get <remote> [local] | put <local> <remote> |\n")
		fmt.Fprintf(os.Stderr, "          mkdir <path> | rm <path>\n\n")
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
	conn, err := net.DialTimeout("tcp", *addr, *timeout)
	if err != nil {
		fmt.Fprintf(os.Stderr, "boardfs: cannot reach %s: %v\n", *addr, err)
		os.Exit(1)
	}
	defer func() { _ = conn.Close() }()
	if err := conn.SetDeadline(time.Now().Add(*timeout)); err != nil {
		fmt.Fprintf(os.Stderr, "boardfs: %v\n", err)
		os.Exit(1)
	}
	if err := run(conn, flag.Args()); err != nil {
		fmt.Fprintf(os.Stderr, "boardfs: %v\n", err)
		os.Exit(1)
	}
}

func run(conn net.Conn, args []string) error {
	r := bufio.NewReader(conn)
	switch args[0] {
	case "ping":
		return ping(conn, r)
	case "ls":
		return list(conn, r, arg(args, 1, "/"))
	case "stat":
		return stat(conn, r, arg(args, 1, "/"))
	case "get":
		return get(conn, r, arg(args, 1, ""), arg(args, 2, ""))
	case "put":
		return put(conn, r, arg(args, 1, ""), arg(args, 2, ""))
	case "mkdir":
		return simple(conn, r, proto.CmdMkdir, arg(args, 1, ""))
	case "rm":
		return simple(conn, r, proto.CmdRm, arg(args, 1, ""))
	default:
		flag.Usage()
		return fmt.Errorf("unknown command %q", args[0])
	}
}

func arg(args []string, i int, fallback string) string {
	if i < len(args) {
		return args[i]
	}
	return fallback
}

func ask(conn io.Writer, r *bufio.Reader, line string) ([]string, error) {
	if _, err := fmt.Fprintf(conn, "%s\n", line); err != nil {
		return nil, err
	}
	return proto.ReadReply(r)
}

func ping(conn net.Conn, r *bufio.Reader) error {
	fields, err := ask(conn, r, proto.CmdPing)
	if err != nil {
		return err
	}
	fmt.Printf("alive, up %s\n", uptimeOf(fields))
	return nil
}

// uptimeOf renders PING's nanoseconds, or says so when the board did not
// send any — a reply understood but short is different from no reply.
func uptimeOf(fields []string) string {
	if len(fields) == 0 {
		return "(no uptime reported)"
	}
	ns, err := strconv.ParseInt(fields[0], 10, 64)
	if err != nil {
		return "(unintelligible uptime " + fields[0] + ")"
	}
	return time.Duration(ns).Round(time.Millisecond).String()
}

func list(conn net.Conn, r *bufio.Reader, path string) error {
	fields, err := ask(conn, r, proto.CmdList+" "+path)
	if err != nil {
		return err
	}
	count, err := strconv.Atoi(firstOr(fields, "0"))
	if err != nil {
		return fmt.Errorf("unintelligible count %q", firstOr(fields, ""))
	}
	for i := 0; i < count; i++ {
		line, err := r.ReadString('\n')
		if err != nil {
			return err
		}
		fmt.Print(line)
	}
	return nil
}

func stat(conn net.Conn, r *bufio.Reader, path string) error {
	fields, err := ask(conn, r, proto.CmdStat+" "+path)
	if err != nil {
		return err
	}
	fmt.Printf("%s\n", joined(fields))
	return nil
}

func get(conn net.Conn, r *bufio.Reader, remote, local string) error {
	if remote == "" {
		return fmt.Errorf("get needs a remote path")
	}
	fields, err := ask(conn, r, proto.CmdGet+" "+remote)
	if err != nil {
		return err
	}
	size, err := strconv.ParseInt(firstOr(fields, "-1"), 10, 64)
	if err != nil || size < 0 {
		return fmt.Errorf("unintelligible size %q", firstOr(fields, ""))
	}
	out := io.Writer(os.Stdout)
	if local != "" {
		f, err := os.Create(local)
		if err != nil {
			return err
		}
		defer func() { _ = f.Close() }()
		out = f
	}
	/* **Exactly `size` bytes.** Copying until EOF would also consume the
	 * next reply if the connection were reused, and would make a truncated
	 * transfer indistinguishable from a complete one. */
	n, err := io.CopyN(out, r, size)
	if err != nil {
		return fmt.Errorf("read %d of %d bytes: %w", n, size, err)
	}
	if local != "" {
		fmt.Fprintf(os.Stderr, "%d bytes -> %s\n", n, local)
	}
	return nil
}

func put(conn net.Conn, r *bufio.Reader, local, remote string) error {
	if local == "" || remote == "" {
		return fmt.Errorf("put needs a local and a remote path")
	}
	body, err := os.ReadFile(local)
	if err != nil {
		return err
	}
	if _, err := fmt.Fprintf(conn, "%s %s %d\n", proto.CmdPut, remote, len(body)); err != nil {
		return err
	}
	/* The body goes immediately after the command line and before the reply
	 * is read: the server is already waiting for exactly this many bytes,
	 * and waiting for a reply first would deadlock both ends. */
	if _, err := conn.Write(body); err != nil {
		return err
	}
	if _, err := proto.ReadReply(r); err != nil {
		return err
	}
	fmt.Fprintf(os.Stderr, "%d bytes -> %s\n", len(body), remote)
	return nil
}

func simple(conn net.Conn, r *bufio.Reader, verb, path string) error {
	if path == "" {
		return fmt.Errorf("%s needs a path", verb)
	}
	_, err := ask(conn, r, verb+" "+path)
	return err
}

func firstOr(fields []string, fallback string) string {
	if len(fields) == 0 {
		return fallback
	}
	return fields[0]
}

func joined(fields []string) string {
	out := ""
	for i, f := range fields {
		if i > 0 {
			out += " "
		}
		out += f
	}
	return out
}
