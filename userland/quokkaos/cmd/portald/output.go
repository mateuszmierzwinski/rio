package main

import (
	"embed"
	"html/template"
	"net/http"

	"github.com/gin-gonic/gin"
)

//go:embed web/page.html web/logo.webp
var web embed.FS

// The welcome page, read once: its words are put in by html/template, which
// makes whatever the owner wrote plain text on the page.
var welcomePage = template.Must(template.ParseFS(web, "web/page.html"))

// showPage writes the welcome page. It is never kept by a browser: what it says changes when the guest connects.
func showPage(g *gin.Context, p page) {
	g.Header("Cache-Control", "no-store")
	g.Header("Content-Type", "text/html; charset=utf-8")
	g.Status(http.StatusOK)
	_ = welcomePage.Execute(g.Writer, p)
}

// showLogo writes RIO's logo.
func showLogo(g *gin.Context) {
	logo, err := web.ReadFile("web/logo.webp")
	if err != nil {
		g.Status(http.StatusNotFound)
		return
	}
	g.Data(http.StatusOK, "image/webp", logo)
}

// sendToThePage sends a guest who asked for anything else to the welcome
// page, by this computer's own address: never by a name the guest gave.
func sendToThePage(g *gin.Context, state gateState) {
	g.Header("Cache-Control", "no-store")
	g.Redirect(http.StatusFound, "http://"+state.address.String()+"/")
}
