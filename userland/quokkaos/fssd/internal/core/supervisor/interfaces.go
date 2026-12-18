// Package supervisor runs the protocol servers: it starts each enabled one,
// stops a disabled one, restarts one whose settings changed (a new port
// takes effect without restarting fssd), and reports each one's state to
// the panel.
//
// The protocols themselves are plugged in from the composition root as
// Launchers — the core never imports a protocol package.
package supervisor

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Launcher makes one protocol's server for given settings.
type Launcher interface {
	// Open binds the server's listener (so a port already in use is an
	// error here, before anything runs) and returns it ready to serve.
	Open(cfg config.ProtocolConfig) (Runner, error)
}

// Runner is a bound server.
type Runner interface {
	// Serve runs until ctx ends, then closes the listener and every
	// connection and returns.
	Serve(ctx context.Context) error
}

// Supervisor owns the protocol servers' goroutines.
type Supervisor interface {
	// Apply brings the servers in line with settings.
	Apply(settings map[shares.Protocol]config.ProtocolConfig)
	// Status is each protocol's state now.
	Status() map[shares.Protocol]Status
	// Stop ends every server and waits for them.
	Stop()
}
