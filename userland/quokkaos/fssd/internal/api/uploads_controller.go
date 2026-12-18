package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// uploadsController is the resumable chunked upload API.
type uploadsController struct {
	uploads   uploads.Service
	chunkSize int64
	log       *slog.Logger
}

func (u *uploadsController) Register(g Groups) {
	g.Session.POST("/api/uploads", u.begin)
	g.Session.GET(uploadRoute, u.status)
	g.Session.PUT(uploadRoute, u.put)
	g.Session.POST("/api/uploads/:id/complete", u.complete)
	g.Session.DELETE(uploadRoute, u.abort)
}

func (u *uploadsController) begin(c *gin.Context) {
	var req uploadBeginRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, u.log, err)
		return
	}
	st, err := u.uploads.Begin(c.Request.Context(), principalOf(c), req.Share, req.Path, req.Size)
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	writeJSON(c, http.StatusCreated, toUpload(st))
}

func (u *uploadsController) status(c *gin.Context) {
	st, err := u.uploads.Status(principalOf(c), c.Param("id"))
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	writeJSON(c, http.StatusOK, toUpload(st))
}

// put stores one chunk named by Content-Range. The body is held to the
// chunk size before anything reads it, and a declared Content-Length must
// match the range.
func (u *uploadsController) put(c *gin.Context) {
	cr, err := parseContentRange(c.GetHeader("Content-Range"))
	if err == nil && c.Request.ContentLength >= 0 && c.Request.ContentLength != cr.End-cr.Start+1 {
		err = uploads.ErrShortChunk
	}
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, u.chunkSize+1)
	body := newProgressReader(c.Writer, c.Request)
	st, err := u.uploads.Put(c.Request.Context(), principalOf(c), c.Param("id"), cr.Start, cr.End, cr.Total, body)
	extendAnswer(c.Writer)
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	writeJSON(c, http.StatusOK, toUpload(st))
}

func (u *uploadsController) complete(c *gin.Context) {
	extendAnswer(c.Writer) // committing syncs the file: as long as the disk takes
	err := u.uploads.Complete(c.Request.Context(), principalOf(c), c.Param("id"))
	extendAnswer(c.Writer)
	if err != nil {
		writeError(c, u.log, err)
		return
	}
	writeOK(c)
}

func (u *uploadsController) abort(c *gin.Context) {
	if err := u.uploads.Abort(c.Request.Context(), principalOf(c), c.Param("id")); err != nil {
		writeError(c, u.log, err)
		return
	}
	writeOK(c)
}
