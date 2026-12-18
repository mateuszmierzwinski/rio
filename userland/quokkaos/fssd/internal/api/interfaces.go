// Package api is the panel: its pages, its JSON API and HTTP access to the
// files, on Gin. Controllers glue routes to the core services and nothing
// more; every rule lives in the core.
package api

import (
	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
)

// StatusSource is the protocol servers' state (supervisor.Supervisor).
type StatusSource interface {
	Status() map[shares.Protocol]supervisor.Status
}

// Controller is one domain's routes. Each registers itself on the groups
// the router hands it; none knows the server.
type Controller interface {
	Register(g Groups)
}

// Groups are the router's groups, by who may use them.
type Groups struct {
	// Public needs nothing (setup, sign-in, assets).
	Public gin.IRouter
	// Session needs a signed-in user.
	Session gin.IRouter
	// Admin needs a signed-in administrator.
	Admin gin.IRouter
}
