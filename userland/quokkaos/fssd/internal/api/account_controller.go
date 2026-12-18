package api

import (
	"log/slog"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
)

// accountController is a user's own account: changing their password.
type accountController struct {
	accounts accounts.Service
	sessions sessions.Store
	log      *slog.Logger
}

func (a *accountController) Register(g Groups) {
	g.Session.PUT("/api/account/password", a.changePassword)
}

// changePassword needs the current password; it ends every other session
// of the user (a stolen session dies with the old password) and starts a
// new one for this browser.
func (a *accountController) changePassword(c *gin.Context) {
	var req passwordChangeRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, a.log, err)
		return
	}
	who := principalOf(c)
	if err := a.accounts.ChangePassword(who.User, req.Current, req.New); err != nil {
		writeError(c, a.log, err)
		return
	}
	a.sessions.DeleteUser(who.User)
	if err := startSession(c, a.sessions, who.User); err != nil {
		writeError(c, a.log, err)
		return
	}
	writeOK(c)
}
