package ftp

import (
	"log/slog"
	"net"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Config is the FTP service's tuning. A zero field takes the default listed
// beside it (see withDefaults).
type Config struct {
	// PassiveMin and PassiveMax bound the ports PASV/EPSV listen on. Both 0
	// means an ephemeral port (tests); an invalid range is treated the same.
	PassiveMin int
	PassiveMax int
	// PublicHost is the IPv4 address advertised in 227 replies (a NAT'd
	// board). Empty, or not an IPv4 literal, means the control connection's
	// local address. Host names are not resolved.
	PublicHost string
	// AllowActive enables PORT/EPRT. Even then the data address must be the
	// control connection's peer on a port >= 1024 (FTP bounce defence).
	AllowActive bool
	// MaxConns caps sessions in total (default 64), MaxConnsPerIP per peer
	// address (default 8).
	MaxConns      int
	MaxConnsPerIP int
	// IdleTimeout is how long a command line may take to arrive (default 5
	// min); a slow sender is cut off when the whole line is late.
	IdleTimeout time.Duration
	// LoginTimeout is how long after connecting a client has to sign in
	// (default 60 s).
	LoginTimeout time.Duration
	// DataTimeout bounds a passive accept, an active dial and every stall of
	// a data transfer (default 30 s).
	DataTimeout time.Duration
	// MaxLoginFailures is how many wrong passwords one connection may send
	// before it is closed (default 3).
	MaxLoginFailures int
	// FailDelay is the pause before a 530 for a wrong password (default 1 s).
	FailDelay time.Duration
}

// The defaults for a zero Config field.
const (
	defaultMaxConns         = 64
	defaultMaxConnsPerIP    = 8
	defaultIdleTimeout      = 5 * time.Minute
	defaultLoginTimeout     = time.Minute
	defaultDataTimeout      = 30 * time.Second
	defaultMaxLoginFailures = 3
	defaultFailDelay        = time.Second
)

// maxLineBytes is the longest command line accepted, CRLF excluded; a
// longer one is answered 500 and the connection closed.
const maxLineBytes = 4096

// maxUserBytes bounds a USER argument.
const maxUserBytes = 256

// Deps is what the FTP service is wired to.
type Deps struct {
	Directory shares.Directory
	Auth      auth.Authenticator
	Log       *slog.Logger
}

// target is a client's path resolved in the virtual namespace.
type target struct {
	// path is absolute and clean: "/", "/share" or "/share/a/b".
	path string
	// share is "" for the virtual root.
	share string
	// name is the remainder inside the share, "" for the share itself.
	name string
}

// entry is one listed thing with what the caller may do to it.
type entry struct {
	info fsys.Info
	perm fsys.Perm
	// fixed is the virtual root or a share's root: listable, never deleted
	// or renamed.
	fixed bool
}

// errorReply is the reply one class of error gets.
type errorReply struct {
	err  error
	code int
	text string
}

// sessionEnv is what one session is given by the service: its settings, the
// two contracts it signs in and serves through, and the command table.
type sessionEnv struct {
	cfg      Config
	dir      shares.Directory
	auth     auth.Authenticator
	log      *slog.Logger
	publicIP net.IP
	commands map[string]commandHandler
	preAuth  map[string]bool
}
