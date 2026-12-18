package api

import (
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files"
)

// filesController is the file browser's API and HTTP file access. Every
// route needs a session; what a user may touch is decided by their grants
// (files.Service over shares.Directory), never by this controller.
type filesController struct {
	files files.Service
	log   *slog.Logger
}

func (f *filesController) Register(g Groups) {
	g.Session.GET("/api/files", f.shares)
	g.Session.GET("/api/files/:share", f.list)
	g.Session.POST("/api/files/:share/mkdir", f.mkdir)
	g.Session.POST("/api/files/:share/rename", f.rename)
	g.Session.POST("/api/files/:share/delete", f.remove)
	g.Session.GET(filesRoute, f.download)
	g.Session.HEAD(filesRoute, f.download)
	g.Session.PUT(filesRoute, f.put)
}

func (f *filesController) shares(c *gin.Context) {
	views, err := f.files.Shares(c.Request.Context(), principalOf(c))
	if err != nil {
		writeError(c, f.log, err)
		return
	}
	writeJSON(c, http.StatusOK, fileSharesResponse{Shares: toFileShares(views)})
}

func (f *filesController) list(c *gin.Context) {
	l, err := f.files.List(c.Request.Context(), principalOf(c), c.Param("share"), c.Query("path"))
	if err != nil {
		writeError(c, f.log, err)
		return
	}
	writeJSON(c, http.StatusOK, toListing(l))
}

func (f *filesController) mkdir(c *gin.Context) {
	var req pathRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, f.log, err)
		return
	}
	if err := f.files.Mkdir(c.Request.Context(), principalOf(c), c.Param("share"), req.Path); err != nil {
		writeError(c, f.log, err)
		return
	}
	writeOK(c)
}

func (f *filesController) rename(c *gin.Context) {
	var req renameRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, f.log, err)
		return
	}
	if err := f.files.Rename(c.Request.Context(), principalOf(c), c.Param("share"), req.From, req.To); err != nil {
		writeError(c, f.log, err)
		return
	}
	writeOK(c)
}

func (f *filesController) remove(c *gin.Context) {
	var req pathRequest
	if err := readJSON(c, &req); err != nil {
		writeError(c, f.log, err)
		return
	}
	if err := f.files.Delete(c.Request.Context(), principalOf(c), c.Param("share"), req.Path); err != nil {
		writeError(c, f.log, err)
		return
	}
	writeOK(c)
}

// download serves a file with Range and If-Range (http.ServeContent over
// the Tree's ReadFile). Only video, audio, raster images and plain text are
// inline; everything else is an octet-stream attachment, and the response
// carries nosniff and a sandboxing CSP (securityHeaders), so an uploaded
// HTML or SVG file can never run as a page of the panel. ?download=1 makes
// even a media file an attachment.
func (f *filesController) download(c *gin.Context) {
	rf, info, err := f.files.Open(c.Request.Context(), principalOf(c), c.Param("share"), filePath(c.Param("path")))
	if err != nil {
		writeError(c, f.log, err)
		return
	}
	defer func() { _ = rf.Close() }()
	ctype, inline := mediaType(info.Name)
	h := c.Writer.Header()
	h.Set("Content-Type", ctype)
	h.Set("Content-Disposition", contentDisposition(info.Name, inline && c.Query("download") != "1"))
	http.ServeContent(newProgressWriter(c.Writer), c.Request, info.Name, info.ModTime, rf)
}

// put streams a request body (Content-Length or Transfer-Encoding: chunked)
// into a new version of a file, capped at the volume's free space.
func (f *filesController) put(c *gin.Context) {
	body := newProgressReader(c.Writer, c.Request)
	n, err := f.files.Put(c.Request.Context(), principalOf(c), c.Param("share"), filePath(c.Param("path")), body)
	extendAnswer(c.Writer)
	if err != nil {
		writeError(c, f.log, err)
		return
	}
	writeJSON(c, http.StatusCreated, putResponse{Written: n})
}
