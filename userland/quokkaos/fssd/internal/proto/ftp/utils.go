package ftp

import (
	"context"
	"crypto/rand"
	"encoding/binary"
	"errors"
	"fmt"
	"net"
	"strconv"
	"strings"
	"time"
)

// Telnet bytes a control connection may carry (RFC 854).
const (
	telnetIAC      = 0xff
	telnetCmdLow   = 0xf0 // lowest command byte (SE)
	telnetWILL     = 0xfb
	telnetDONT     = 0xfe
	maxBackoff     = time.Second
	minBackoff     = 5 * time.Millisecond
	lowestDataPort = 1024 // active mode never connects to a privileged port
)

// withDefaults fills every zero limit of cfg and drops an unusable passive
// range (both ends then 0: an ephemeral port).
func withDefaults(cfg Config) Config {
	cfg.MaxConns = orInt(cfg.MaxConns, defaultMaxConns)
	cfg.MaxConnsPerIP = orInt(cfg.MaxConnsPerIP, defaultMaxConnsPerIP)
	cfg.MaxLoginFailures = orInt(cfg.MaxLoginFailures, defaultMaxLoginFailures)
	cfg.IdleTimeout = orDuration(cfg.IdleTimeout, defaultIdleTimeout)
	cfg.LoginTimeout = orDuration(cfg.LoginTimeout, defaultLoginTimeout)
	cfg.DataTimeout = orDuration(cfg.DataTimeout, defaultDataTimeout)
	cfg.FailDelay = orDuration(cfg.FailDelay, defaultFailDelay)
	if !validPassiveRange(cfg.PassiveMin, cfg.PassiveMax) {
		cfg.PassiveMin, cfg.PassiveMax = 0, 0
	}
	return cfg
}

// orInt is v, or def when v is not positive.
func orInt(v, def int) int {
	if v <= 0 {
		return def
	}
	return v
}

// orDuration is v, or def when v is not positive.
func orDuration(v, def time.Duration) time.Duration {
	if v <= 0 {
		return def
	}
	return v
}

// validPassiveRange reports whether lo..hi is a usable port range.
func validPassiveRange(lo, hi int) bool {
	return lo > 0 && hi >= lo && hi <= 65535
}

// publicIPv4 is PublicHost as an IPv4 address, nil when it is not one.
func publicIPv4(host string) net.IP {
	ip := net.ParseIP(host)
	if ip == nil {
		return nil
	}
	return ip.To4()
}

// stripTelnet removes Telnet command sequences from a control line in place
// (minimal RFC 854 handling): IAC IAC is a literal 0xff, IAC WILL/WONT/DO/
// DONT drops its option byte too, and any other IAC drops the command byte
// that follows when it is one (IP, DM, ... — what a client sends before ABOR).
func stripTelnet(line []byte) []byte {
	out := line[:0]
	for i := 0; i < len(line); i++ {
		if line[i] != telnetIAC || i+1 >= len(line) {
			out = append(out, line[i])
			continue
		}
		next := line[i+1]
		switch {
		case next == telnetIAC:
			out = append(out, telnetIAC)
			i++
		case next >= telnetWILL && next <= telnetDONT:
			i += 2
		case next >= telnetCmdLow:
			i++
		}
	}
	return out
}

// parseCommand splits one control line (LF already removed) into an upper-
// case verb and its argument. A trailing CR is dropped; any other CR or LF,
// a NUL, or a verb that is not 3–4 letters is errSyntax — so no argument
// can smuggle a second command or a line break into a reply.
func parseCommand(line []byte) (string, string, error) {
	line = stripTelnet(line)
	if n := len(line); n > 0 && line[n-1] == '\r' {
		line = line[:n-1]
	}
	for _, b := range line {
		if b == '\r' || b == '\n' || b == 0 {
			return "", "", errSyntax
		}
	}
	verb, arg, _ := strings.Cut(string(line), " ")
	if !validVerb(verb) {
		return "", "", errSyntax
	}
	return strings.ToUpper(verb), arg, nil
}

// validVerb reports whether a verb is 3 or 4 ASCII letters.
func validVerb(v string) bool {
	if len(v) < 3 || len(v) > 4 {
		return false
	}
	for i := 0; i < len(v); i++ {
		c := v[i] | 0x20
		if c < 'a' || c > 'z' {
			return false
		}
	}
	return true
}

// resolveVirtual is arg resolved against the working directory cwd in the
// virtual namespace: absolute when arg starts with "/", "." dropped and ".."
// taken lexically, never above "/". The result is clean and absolute. Only
// the virtual namespace is resolved here — the in-share remainder still goes
// through fsys.Clean, which refuses what it does not like.
func resolveVirtual(cwd, arg string) string {
	if !strings.HasPrefix(arg, "/") {
		arg = cwd + "/" + arg
	}
	parts := make([]string, 0, 8)
	for _, c := range strings.Split(arg, "/") {
		switch c {
		case "", ".":
		case "..":
			if len(parts) > 0 {
				parts = parts[:len(parts)-1]
			}
		default:
			parts = append(parts, c)
		}
	}
	return "/" + strings.Join(parts, "/")
}

// splitVirtual is a clean virtual path as share and in-share name.
func splitVirtual(path string) target {
	rest := strings.TrimPrefix(path, "/")
	share, name, _ := strings.Cut(rest, "/")
	return target{path: path, share: share, name: name}
}

// stripListOptions drops the ls-style options ("-la", "-a") clients put
// before a LIST/NLST path. A name that really starts with "-" cannot be
// listed this way; it can still be reached with "./-name".
func stripListOptions(arg string) string {
	for strings.HasPrefix(arg, "-") {
		_, rest, _ := strings.Cut(arg, " ")
		arg = strings.TrimLeft(rest, " ")
	}
	return arg
}

// sanitizeText replaces every control character so a name can never break a
// reply or a listing line apart (CRLF injection).
func sanitizeText(s string) string {
	if !hasControl(s) {
		return s
	}
	b := []byte(s)
	for i, c := range b {
		if c < 0x20 || c == 0x7f {
			b[i] = '?'
		}
	}
	return string(b)
}

// hasControl reports whether s holds a control character.
func hasControl(s string) bool {
	for i := 0; i < len(s); i++ {
		if s[i] < 0x20 || s[i] == 0x7f {
			return true
		}
	}
	return false
}

// quotePath is a path as a 257 reply quotes it (RFC 959 appendix II): inside
// double quotes, a quote in the name doubled, control characters replaced.
func quotePath(p string) string {
	return `"` + strings.ReplaceAll(sanitizeText(p), `"`, `""`) + `"`
}

// isAnonymous reports whether a USER name asks for anonymous access, which
// fssd never grants.
func isAnonymous(user string) bool {
	return strings.EqualFold(user, "anonymous") || strings.EqualFold(user, "ftp")
}

// parseRest is a REST argument: a non-negative byte offset.
func parseRest(arg string) (int64, error) {
	n, err := strconv.ParseInt(arg, 10, 64)
	if err != nil || n < 0 {
		return 0, errSyntax
	}
	return n, nil
}

// parsePORT is a PORT argument "h1,h2,h3,h4,p1,p2" as an address.
func parsePORT(arg string) (*net.TCPAddr, error) {
	fields := strings.Split(arg, ",")
	if len(fields) != 6 {
		return nil, errBadAddress
	}
	var b [6]byte
	for i, f := range fields {
		n, err := strconv.ParseUint(strings.TrimSpace(f), 10, 8)
		if err != nil {
			return nil, errBadAddress
		}
		b[i] = byte(n)
	}
	ip := net.IPv4(b[0], b[1], b[2], b[3])
	return &net.TCPAddr{IP: ip, Port: int(b[4])<<8 | int(b[5])}, nil
}

// parseEPRT is an EPRT argument "|1|1.2.3.4|5000|" (RFC 2428) as an address;
// the first character is the delimiter.
func parseEPRT(arg string) (*net.TCPAddr, error) {
	if len(arg) < 2 {
		return nil, errBadAddress
	}
	parts := strings.Split(arg[1:], arg[:1])
	if len(parts) != 4 || parts[3] != "" {
		return nil, errBadAddress
	}
	ip := net.ParseIP(parts[1])
	port, err := strconv.ParseUint(parts[2], 10, 16)
	if ip == nil || err != nil || familyMismatch(parts[0], ip) {
		return nil, errBadAddress
	}
	return &net.TCPAddr{IP: ip, Port: int(port)}, nil
}

// familyMismatch reports whether an RFC 2428 protocol number disagrees with
// the address given ("1" IPv4, "2" IPv6; anything else is a mismatch).
func familyMismatch(proto string, ip net.IP) bool {
	switch proto {
	case "1":
		return ip.To4() == nil
	case "2":
		return ip.To4() != nil
	default:
		return true
	}
}

// checkActiveTarget refuses an active-mode address that is not the control
// connection's peer or names a privileged port: the FTP bounce attack uses
// the server to connect to a third party (CVE-1999-0017 class).
func checkActiveTarget(addr *net.TCPAddr, peer net.IP) error {
	if !addr.IP.Equal(peer) || addr.Port < lowestDataPort {
		return errBounce
	}
	return nil
}

// addressFamily is the RFC 2428 protocol number of ip: 1 IPv4, 2 IPv6.
func addressFamily(ip net.IP) int {
	if ip.To4() != nil {
		return 1
	}
	return 2
}

// remoteIP is the IP of a connection's address (nil when it is not TCP).
func remoteIP(addr net.Addr) net.IP {
	if a, ok := addr.(*net.TCPAddr); ok {
		return a.IP
	}
	return nil
}

// ipKey is an address as the connection limiter counts it; an IPv4 address
// reached over IPv6 counts as the same peer.
func ipKey(ip net.IP) string {
	if v4 := ip.To4(); v4 != nil {
		return v4.String()
	}
	return ip.String()
}

// nextBackoff doubles an accept-retry delay between minBackoff and maxBackoff.
func nextBackoff(d time.Duration) time.Duration {
	if d < minBackoff {
		return minBackoff
	}
	return min(2*d, maxBackoff)
}

// sleepCtx waits d, or less when ctx ends first; it reports whether the full
// wait happened.
func sleepCtx(ctx context.Context, d time.Duration) bool {
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-t.C:
		return true
	case <-ctx.Done():
		return false
	}
}

// randomOffset is an unpredictable number in [0, n): the first passive port
// tried, so a neighbour cannot guess the next one.
func randomOffset(n int) int {
	var b [4]byte
	if n <= 1 {
		return 0
	}
	_, _ = rand.Read(b[:])
	return int(binary.BigEndian.Uint32(b[:]) % uint32(n)) // #nosec G115 -- n is a passive port-range width, 1 < n <= 65535
}

// earliest is the sooner of two deadlines.
func earliest(a, b time.Time) time.Time {
	if b.Before(a) {
		return b
	}
	return a
}

// wrapLocal marks a transfer error as the file side's, keeping the original
// (an fsys error) reachable for the reply table.
func wrapLocal(err error) error {
	if err == nil {
		return nil
	}
	return fmt.Errorf("%w: %w", errLocal, err)
}

// replyForError is the reply an error gets: the first row of errorReplies it
// matches, otherwise a generic 451 with no detail.
func replyForError(err error) (int, string) {
	for _, r := range errorReplies {
		if errors.Is(err, r.err) {
			return r.code, r.text
		}
	}
	return 451, msgLocalError
}

// isTimeout reports whether err is a deadline passing.
func isTimeout(err error) bool {
	var ne net.Error
	return errors.As(err, &ne) && ne.Timeout()
}

// runsDuringTransfer reports whether a command is answered while a transfer
// is still running; every other command waits for it to end (RFC 959 §4.1.3).
func runsDuringTransfer(verb string) bool {
	switch verb {
	case "ABOR", "QUIT", "STAT", "NOOP":
		return true
	default:
		return false
	}
}

// keepsRest reports whether a command leaves a pending REST offset in
// place: REST itself and the data-connection setup clients send between
// REST and RETR/STOR (FileZilla and lftp send REST before PASV).
func keepsRest(verb string) bool {
	switch verb {
	case "REST", "PASV", "EPSV", "PORT", "EPRT", "TYPE", "MODE", "STRU", "NOOP":
		return true
	default:
		return false
	}
}
