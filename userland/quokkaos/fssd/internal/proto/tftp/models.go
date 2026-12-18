package tftp

import (
	"log/slog"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Config is the server's limits and timings. A zero field takes its default
// (see withDefaults), so Config{} is a working configuration.
type Config struct {
	// MaxBlockSize caps a negotiated blksize (RFC 2348). Default 1468: a
	// block plus the IP, UDP and TFTP headers fits a 1500-byte Ethernet MTU
	// without fragmenting. At most 65464.
	MaxBlockSize int
	// MaxWindowSize caps a negotiated windowsize (RFC 7440). Default 64.
	MaxWindowSize int
	// MaxWindowBytes caps the unacknowledged bytes one transfer holds in
	// memory; the window is narrowed to fit. Default 1 MiB.
	MaxWindowBytes int
	// Timeout is the first retransmission timeout when the client does not
	// ask for one (RFC 2349). Each retry doubles it, up to 8 times. Default 1 s.
	Timeout time.Duration
	// Retries is how many times a packet is sent again before the transfer
	// is given up. Default 5.
	Retries int
	// MaxTransfers caps transfers running at once. Default 64.
	MaxTransfers int
	// MaxPerClient caps transfers running at once for one client IP. Default 8.
	MaxPerClient int
	// MaxRequestSize is the largest request datagram read; a larger one is
	// malformed. Default 512 (RFC 1350's packet size).
	MaxRequestSize int
	// TransferDeadline bounds one whole transfer. Default 30 minutes.
	TransferDeadline time.Duration
}

// Deps is what the server is wired to. Auth is unused — a booting machine
// has no password to give — and kept so every protocol has the same Deps.
type Deps struct {
	Directory shares.Directory
	Auth      auth.Authenticator
	Log       *slog.Logger
}

// Opcodes (RFC 1350, RFC 2347).
const (
	opRRQ   uint16 = 1
	opWRQ   uint16 = 2
	opDATA  uint16 = 3
	opACK   uint16 = 4
	opERROR uint16 = 5
	opOACK  uint16 = 6
)

// Error codes (RFC 1350, RFC 2347).
const (
	codeUndefined  uint16 = 0
	codeNotFound   uint16 = 1
	codeAccess     uint16 = 2
	codeIllegal    uint16 = 4
	codeUnknownTID uint16 = 5
)

// Transfer modes (lower-cased; the wire is case-insensitive).
const (
	modeOctet    = "octet"
	modeNetascii = "netascii"
)

// Protocol bounds.
const (
	defaultBlockSize = 512   // RFC 1350
	minBlockSize     = 8     // RFC 2348
	maxBlockSize     = 65464 // RFC 2348
	minTimeoutSecs   = 1     // RFC 2349
	maxTimeoutSecs   = 255   // RFC 2349
	maxOptions       = 16    // options read from one request; the rest ignored
	maxNumberDigits  = 9     // an option value longer than this is not a number we accept
	maxBackoffShift  = 3     // retransmission timeout grows to at most 8× its base
	recvBufferSize   = 516   // ACKs are 4 bytes; a longer ERROR is read truncated
	dataHeaderSize   = 4
)

// option is one RFC 2347 name/value pair, name lower-cased.
type option struct {
	name  string
	value string
}

// request is a decoded RRQ or WRQ.
type request struct {
	opcode   uint16
	filename string
	mode     string
	options  []option
}

// optionSet records which options were accepted, so the OACK names them.
type optionSet uint8

// The options the server negotiates.
const (
	optBlksize optionSet = 1 << iota
	optTimeout
	optTsize
	optWindow
)

// params is what one transfer runs with after option negotiation.
type params struct {
	blockSize int
	window    int
	timeout   time.Duration
	tsize     int64
	accepted  optionSet
}

// errorMapping turns one core error into the TFTP error the client sees.
type errorMapping struct {
	err   error
	reply *protoError
}
