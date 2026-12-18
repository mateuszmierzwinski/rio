package tftp

import (
	"bytes"
	"encoding/binary"
	"errors"
	"log/slog"
	"net"
	"net/netip"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Config defaults (see Config for why each is what it is).
const (
	defaultMaxBlockSize   = 1468
	defaultMaxWindowSize  = 64
	defaultMaxWindowBytes = 1 << 20
	defaultTimeout        = time.Second
	defaultRetries        = 5
	defaultMaxTransfers   = 64
	defaultMaxPerClient   = 8
	defaultMaxRequestSize = 512
	defaultDeadline       = 30 * time.Minute
)

// treeErrors maps the core's errors to what a client is told. Anything not
// listed is a generic server error.
var treeErrors = []errorMapping{
	{fsys.ErrNotFound, errNotFound},
	{fsys.ErrIsDir, errNotFound},
	{fsys.ErrNotDir, errNotFound},
	{fsys.ErrInvalidName, errAccess},
	{fsys.ErrReadOnly, errAccess},
	{shares.ErrNoShare, errAccess},
}

// withDefaults fills every zero or out-of-range field of cfg with its default.
func withDefaults(cfg Config) Config {
	cfg.MaxBlockSize = intOr(cfg.MaxBlockSize, minBlockSize, maxBlockSize, defaultMaxBlockSize)
	cfg.MaxWindowSize = intOr(cfg.MaxWindowSize, 1, 65535, defaultMaxWindowSize)
	cfg.MaxWindowBytes = intOr(cfg.MaxWindowBytes, minBlockSize, 1<<30, defaultMaxWindowBytes)
	cfg.Retries = intOr(cfg.Retries, 1, 100, defaultRetries)
	cfg.MaxTransfers = intOr(cfg.MaxTransfers, 1, 1<<20, defaultMaxTransfers)
	cfg.MaxPerClient = intOr(cfg.MaxPerClient, 1, 1<<20, defaultMaxPerClient)
	cfg.MaxRequestSize = intOr(cfg.MaxRequestSize, 4, 65535, defaultMaxRequestSize)
	if cfg.Timeout <= 0 {
		cfg.Timeout = defaultTimeout
	}
	if cfg.TransferDeadline <= 0 {
		cfg.TransferDeadline = defaultDeadline
	}
	return cfg
}

// intOr is v when it lies in [lo, hi], def otherwise.
func intOr(v, lo, hi, def int) int {
	if v < lo || v > hi {
		return def
	}
	return v
}

// loggerOf is l, or a logger that discards everything when l is nil.
func loggerOf(l *slog.Logger) *slog.Logger {
	if l == nil {
		return slog.New(slog.DiscardHandler)
	}
	return l
}

// opcodeOf is a packet's opcode, 0 (no such opcode) when it has none.
func opcodeOf(pkt []byte) uint16 {
	if len(pkt) < 2 {
		return 0
	}
	return binary.BigEndian.Uint16(pkt)
}

// parseRequest decodes an RRQ or WRQ: opcode, filename NUL, mode NUL, then
// option pairs. A filename or mode without its NUL, or an empty filename,
// is malformed; an unfinished trailing option is dropped. Any other opcode
// is errIgnore — the listening socket answers nothing else, so it cannot be
// played against another TFTP host's error replies.
func parseRequest(pkt []byte) (request, error) {
	op := opcodeOf(pkt)
	if op != opRRQ && op != opWRQ {
		return request{}, errIgnore
	}
	fields := splitNulFields(pkt[2:], 2+2*maxOptions)
	if len(fields) < 2 || fields[0] == "" {
		return request{}, errMalformed
	}
	return request{
		opcode:   op,
		filename: fields[0],
		mode:     strings.ToLower(fields[1]),
		options:  collectOptions(fields[2:]),
	}, nil
}

// splitNulFields is b's NUL-terminated strings, at most limit of them. Bytes
// after the last NUL are not a field.
func splitNulFields(b []byte, limit int) []string {
	fields := make([]string, 0, 4)
	for len(fields) < limit {
		i := bytes.IndexByte(b, 0)
		if i < 0 {
			break
		}
		fields = append(fields, string(b[:i]))
		b = b[i+1:]
	}
	return fields
}

// collectOptions pairs fields into options with lower-cased names. The first
// occurrence of a name wins; a name without a value is dropped.
func collectOptions(fields []string) []option {
	opts := make([]option, 0, len(fields)/2)
	seen := make(map[string]bool, len(fields)/2)
	for i := 0; i+1 < len(fields); i += 2 {
		name := strings.ToLower(fields[i])
		if seen[name] {
			continue
		}
		seen[name] = true
		opts = append(opts, option{name: name, value: fields[i+1]})
	}
	return opts
}

// parseNumber reads an option value: plain decimal digits, no sign, at most
// maxNumberDigits of them (so no overflow is possible).
func parseNumber(s string) (int, bool) {
	if s == "" || len(s) > maxNumberDigits {
		return 0, false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return 0, false
		}
	}
	n, err := strconv.Atoi(s)
	return n, err == nil
}

// negotiate decides a transfer's parameters from the client's options
// (RFC 2347): unknown and invalid options are ignored, accepted ones are
// clamped to the configured caps, and the window is narrowed so the
// unacknowledged data fits cfg.MaxWindowBytes. size is the file's size,
// answered for tsize in octet mode only (netascii's size is not known
// without converting the whole file).
func negotiate(opts []option, cfg Config, size int64, octet bool) params {
	p := params{blockSize: defaultBlockSize, window: 1, timeout: cfg.Timeout}
	for _, o := range opts {
		applyOption(&p, o, cfg, size, octet)
	}
	p.window = fitWindow(p.window, p.blockSize, cfg.MaxWindowBytes)
	return p
}

// applyOption takes one option into p when it is known and valid.
func applyOption(p *params, o option, cfg Config, size int64, octet bool) {
	v, ok := parseNumber(o.value)
	if !ok {
		return
	}
	switch o.name {
	case "blksize":
		if b, ok := clampBlockSize(v, cfg.MaxBlockSize); ok {
			p.blockSize, p.accepted = b, p.accepted|optBlksize
		}
	case "timeout":
		if v >= minTimeoutSecs && v <= maxTimeoutSecs {
			p.timeout, p.accepted = time.Duration(v)*time.Second, p.accepted|optTimeout
		}
	case "tsize":
		if octet {
			p.tsize, p.accepted = size, p.accepted|optTsize
		}
	case "windowsize":
		if w, ok := clampWindow(v, cfg.MaxWindowSize); ok {
			p.window, p.accepted = w, p.accepted|optWindow
		}
	}
}

// clampBlockSize accepts a requested blksize of at least 8 and lowers it to
// limit; below 8 the option is refused (ignored).
func clampBlockSize(v, limit int) (int, bool) {
	if v < minBlockSize {
		return 0, false
	}
	return min(v, limit, maxBlockSize), true
}

// clampWindow accepts a requested windowsize of at least 1, lowered to limit.
func clampWindow(v, limit int) (int, bool) {
	if v < 1 {
		return 0, false
	}
	return min(v, limit), true
}

// fitWindow narrows window so window blocks of blockSize fit maxBytes, never
// below one block.
func fitWindow(window, blockSize, maxBytes int) int {
	return max(1, min(window, maxBytes/blockSize))
}

// oackOptions is the OACK's content: each accepted option with the value
// the transfer will use, in a fixed order.
func oackOptions(p params) []option {
	opts := make([]option, 0, 4)
	if p.accepted&optBlksize != 0 {
		opts = append(opts, option{"blksize", strconv.Itoa(p.blockSize)})
	}
	if p.accepted&optTimeout != 0 {
		opts = append(opts, option{"timeout", strconv.Itoa(int(p.timeout / time.Second))})
	}
	if p.accepted&optTsize != 0 {
		opts = append(opts, option{"tsize", strconv.FormatInt(p.tsize, 10)})
	}
	if p.accepted&optWindow != 0 {
		opts = append(opts, option{"windowsize", strconv.Itoa(p.window)})
	}
	return opts
}

// parseAck is an ACK's block number; false for anything else.
func parseAck(pkt []byte) (uint16, bool) {
	if len(pkt) < 4 || opcodeOf(pkt) != opACK {
		return 0, false
	}
	return binary.BigEndian.Uint16(pkt[2:]), true
}

// resolveAck turns a 16-bit ACK into the absolute block it acknowledges,
// given the last absolute block acknowledged and the last one sent. Block
// numbers wrap past 65535 to 0, so only an ACK within (acked, sent] — or a
// duplicate of acked itself — means anything; anything else is stale.
func resolveAck(acked, sent uint64, block uint16) (uint64, bool) {
	delta := uint64(block - uint16(acked)) // #nosec G115 -- block numbers are modulo 2^16 (RFC 1350); the truncation is the wrap
	if delta > sent-acked {
		return 0, false
	}
	return acked + delta, true
}

// backoff is the retransmission timeout for a retry: base doubled per
// attempt, at most 8× base.
func backoff(base time.Duration, attempt int) time.Duration {
	return base << min(max(attempt, 0), maxBackoffShift)
}

// addrPortOf is a UDP address as a comparable value (IPv4-mapped addresses
// unmapped); false for anything that is not a UDP address.
func addrPortOf(a net.Addr) (netip.AddrPort, bool) {
	u, ok := a.(*net.UDPAddr)
	if !ok || u == nil {
		return netip.AddrPort{}, false
	}
	ap := u.AddrPort()
	return netip.AddrPortFrom(ap.Addr().Unmap(), ap.Port()), ap.Addr().IsValid()
}

// acceptableSource reports whether a packet's source may be answered at all.
// Port 0 cannot be a real sender, and unspecified, multicast and broadcast
// sources are forged: answering them reflects traffic onto a whole network.
func acceptableSource(ap netip.AddrPort) bool {
	ip := ap.Addr()
	return ap.Port() != 0 && ip.IsValid() && !ip.IsUnspecified() && !ip.IsMulticast() &&
		ip != netip.AddrFrom4([4]byte{255, 255, 255, 255})
}

// treeName maps a TFTP filename to the boot share's name for it. A leading
// "/" is dropped (clients send "/pxelinux.0" and "pxelinux.0" alike);
// anything fsys.Clean refuses — "..", NUL, a backslash — is an access
// violation, and an empty name is not a file.
func treeName(filename string) (string, error) {
	name, err := fsys.Clean(filename)
	if err != nil {
		return "", errAccess
	}
	if name == "" {
		return "", errNotFound
	}
	return name, nil
}

// treeError is the reply for an error from the Directory or the Tree.
func treeError(err error) *protoError {
	for _, m := range treeErrors {
		if errors.Is(err, m.err) {
			return m.reply
		}
	}
	return errServer
}

// asProtoError is err as the reply it carries, or a generic server error.
func asProtoError(err error) *protoError {
	var pe *protoError
	if errors.As(err, &pe) {
		return pe
	}
	return errServer
}

// readError classifies a socket read error: a deadline is errTimeout.
func readError(err error) error {
	var ne net.Error
	if errors.As(err, &ne) && ne.Timeout() {
		return errTimeout
	}
	return err
}

// expandNetascii is one byte in netascii (RFC 764): LF becomes CR LF, CR
// becomes CR NUL, anything else is itself. second reports whether the
// second byte is part of the result.
func expandNetascii(c byte) (first, next byte, second bool) {
	switch c {
	case '\n':
		return '\r', '\n', true
	case '\r':
		return '\r', 0, true
	}
	return c, 0, false
}

// nilIfSome is err when nothing was read, nil otherwise (io.Reader's
// contract lets the error wait for the next call).
func nilIfSome(n int, err error) error {
	if n > 0 {
		return nil
	}
	return err
}
