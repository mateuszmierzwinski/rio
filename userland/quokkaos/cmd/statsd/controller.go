package main

import (
	"embed"
	"io/fs"
	"net/http"
	"os"
	"strings"

	"github.com/gin-gonic/gin"
)

//go:embed web
var webFiles embed.FS

// controller serves the page, its assets and the JSON it polls.
type controller struct {
	stats Snapshotter
	host  string
}

func newRouter(s Snapshotter) (*gin.Engine, error) {
	static, err := fs.Sub(webFiles, "web/static")
	if err != nil {
		return nil, err
	}
	host, _ := os.Hostname()
	c := &controller{stats: s, host: host}
	r := gin.New()
	r.Use(gin.Recovery(), securityHeaders)
	r.GET("/", c.index)
	r.GET("/api/stats", c.snapshot)
	r.GET("/healthz", func(ctx *gin.Context) { ctx.String(http.StatusOK, "ok\n") })
	r.GET("/static/*file", staticFiles(static))
	return r, nil
}

// securityHeaders stops the page being framed or sniffed, and limits it to
// its own origin's scripts, styles and fonts.
func securityHeaders(ctx *gin.Context) {
	h := ctx.Writer.Header()
	h.Set("Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'")
	h.Set("X-Content-Type-Options", "nosniff")
	h.Set("X-Frame-Options", "DENY")
	h.Set("Referrer-Policy", "no-referrer")
	ctx.Next()
}

// staticFiles serves the embedded assets, files only: a directory is a 404
// rather than a listing.
func staticFiles(static fs.FS) gin.HandlerFunc {
	files := http.FileServer(http.FS(static))
	return func(ctx *gin.Context) {
		name := strings.TrimPrefix(ctx.Param("file"), "/")
		if fi, err := fs.Stat(static, name); err != nil || fi.IsDir() {
			ctx.Status(http.StatusNotFound)
			return
		}
		ctx.Request.URL.Path = "/" + name
		files.ServeHTTP(ctx.Writer, ctx.Request)
	}
}

func (c *controller) index(ctx *gin.Context) {
	page, err := webFiles.ReadFile("web/index.html")
	if err != nil {
		ctx.Status(http.StatusInternalServerError)
		return
	}
	ctx.Data(http.StatusOK, "text/html; charset=utf-8", page)
}

func (c *controller) snapshot(ctx *gin.Context) {
	s := c.stats.Take()
	s.Host = c.host
	ctx.JSON(http.StatusOK, s)
}
