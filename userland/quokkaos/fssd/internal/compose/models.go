package compose

import (
	"io/fs"
	"log/slog"
	"net/http"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/janitor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// Options is what the stack is built from.
type Options struct {
	// StateDir holds config.json, uploads.json and the sealing key.
	StateDir string
	// Volumes is the system's drives; VolumesRoot is where they are mounted.
	Volumes     drives.Volumes
	VolumesRoot string
	// PanelPort is reserved: no protocol may take it.
	PanelPort int
	Plugins   ProtocolPlugins
	Web       fs.FS
	Log       *slog.Logger
	// MaxPut caps one streamed PUT /files upload.
	MaxPut int64
}

// Stack is the built application: the panel's handler and the services the
// caller starts, stops and hands to the protocols.
type Stack struct {
	Handler    http.Handler
	Directory  shares.Directory
	Auth       auth.Authenticator
	Accounts   accounts.Service
	Drives     drives.Service
	Protocols  protocols.Service
	Supervisor supervisor.Supervisor
	Uploads    uploads.Service
	Janitor    janitor.Janitor
}
