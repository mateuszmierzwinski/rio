// Package compose builds fssd's whole stack from its options — the one
// wiring shared by cmd/fssd and the black-box test suites, so the tests run
// exactly what ships. The protocol servers are not built here: the caller
// plugs them in (ProtocolPlugins), so this package imports no protocol.
package compose

import (
	"log/slog"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
)

// ProtocolPlugins makes the protocol launchers once the Directory and the
// Authenticator exist.
type ProtocolPlugins interface {
	Launchers(dir shares.Directory, a auth.Authenticator, log *slog.Logger) map[shares.Protocol]supervisor.Launcher
}
