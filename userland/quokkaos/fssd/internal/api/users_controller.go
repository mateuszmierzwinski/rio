package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
)

// usersController is the administrators' user management.
type usersController struct {
	accounts accounts.Service
	sessions sessions.Store
	log      *slog.Logger
}

func (u *usersController) Register(g Groups) {
	g.Admin.GET("/api/users", u.list)
	g.Admin.POST("/api/users", u.create)
	g.Admin.PATCH("/api/users/:name", u.update)
	g.Admin.PUT("/api/users/:name/password", u.resetPassword)
	g.Admin.POST("/api/users/:name/s3", u.rotateS3)
	g.Admin.DELETE("/api/users/:name", u.remove)
}

func (u *usersController) list(c *gin.Context) {
	writeJSON(c, http.StatusOK, toUsers(u.accounts.List()))
}

// create answers the new user with their S3 secret — the only time it is shown.
func (u *usersController) create(c *gin.Context) {
	var req userCreateRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, u.log, err)
		return
	}
	created, err := u.accounts.Create(req.Name, req.Password, req.Admin)
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	u.log.Info("user created", "user", created.User.Name, "admin", created.User.Admin, "by", principalOf(c).User)
	writeJSON(c, http.StatusCreated, userCreatedResponse{User: toUser(created.User), S3: toS3(created.S3)})
}

// update changes the administrator flag.
func (u *usersController) update(c *gin.Context) {
	var req userUpdateRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, u.log, err)
		return
	}
	if err := u.accounts.SetAdmin(c.Param("name"), req.Admin); err != nil {
		writeError(c, u.log, err)
		return
	}
	writeOK(c)
}

// resetPassword sets a user's password and signs them out everywhere.
func (u *usersController) resetPassword(c *gin.Context) {
	var req passwordResetRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, u.log, err)
		return
	}
	name := c.Param("name")
	if err := u.accounts.ResetPassword(name, req.Password); err != nil {
		writeError(c, u.log, err)
		return
	}
	u.sessions.DeleteUser(name)
	writeOK(c)
}

// rotateS3 replaces a user's S3 key pair; the new secret is shown once.
func (u *usersController) rotateS3(c *gin.Context) {
	creds, err := u.accounts.RotateS3(c.Param("name"))
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	writeJSON(c, http.StatusOK, toS3(creds))
}

// remove deletes a user (never the last administrator) and their sessions.
func (u *usersController) remove(c *gin.Context) {
	name := c.Param("name")
	if err := u.accounts.Delete(name); err != nil {
		writeError(c, u.log, err)
		return
	}
	u.sessions.DeleteUser(name)
	u.log.Info("user deleted", "user", name, "by", principalOf(c).User)
	writeOK(c)
}
