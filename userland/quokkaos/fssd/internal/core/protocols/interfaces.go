// Package protocols is the global protocol settings — enabled, port, FTP's
// passive range and public host, the S3 region — validated here and handed
// to the supervisor, which restarts exactly the servers whose settings
// changed.
package protocols

import (
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// Applier is told the settings after every change (supervisor.Supervisor).
type Applier interface {
	Apply(settings map[shares.Protocol]config.ProtocolConfig)
}

// Service reads and changes the settings.
type Service interface {
	Settings() map[shares.Protocol]config.ProtocolConfig
	Set(p shares.Protocol, c config.ProtocolConfig) error
	// ApplyCurrent hands the stored settings to the Applier (at start).
	ApplyCurrent()
}
