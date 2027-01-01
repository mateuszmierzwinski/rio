package main

import (
	"net"
	"net/http"
	"net/netip"

	"github.com/gin-gonic/gin"
)

const (
	pathAccept = "/rio-portal/accept"
	pathLogo   = "/rio-portal/logo.webp"
)

// controller is the welcome page's door (plan E4.35; Matt, 2026-12-31:
// "Make captive portal RIO branded with logotypes etc."): a guest of the
// gated interface is shown RIO's page whatever they asked for, and is let
// through when they press Connect. Nobody else is answered.
type controller struct {
	gate    gate
	welcome func() string // the owner's own words for the page, read when it is shown
}

func newController(g gate, welcome func() string) *controller {
	return &controller{gate: g, welcome: welcome}
}

// plug puts the door on a server: the accepting, the logo, and everything else.
func (c *controller) plug(router *gin.Engine) {
	router.POST(pathAccept, c.accept)
	router.GET(pathLogo, c.guestsOnly(showLogo))
	router.NoRoute(c.anything)
}

// guestOf gives the asking computer's address and how the gate stands;
// ok is false for anybody who is not a guest of the gated interface.
func (c *controller) guestOf(g *gin.Context) (netip.Addr, gateState, bool) {
	state := c.gate.State()
	host, _, err := net.SplitHostPort(g.Request.RemoteAddr)
	if err != nil {
		return netip.Addr{}, state, false
	}
	computer, err := netip.ParseAddr(host)
	return computer, state, err == nil && state.isGuest(computer)
}

// guestsOnly answers guests with `show` and everybody else with nothing.
func (c *controller) guestsOnly(show func(*gin.Context)) gin.HandlerFunc {
	return func(g *gin.Context) {
		if _, _, ok := c.guestOf(g); !ok {
			g.Status(http.StatusNotFound)
			return
		}
		show(g)
	}
}

// anything answers whatever a guest asked for: the page when they asked
// this computer for its first page, and the way to the page otherwise (a
// phone asks a test address of its maker's and shows the page it is sent to).
func (c *controller) anything(g *gin.Context) {
	computer, state, ok := c.guestOf(g)
	if !ok {
		g.Status(http.StatusNotFound)
		return
	}
	if g.Request.Method != http.MethodGet && g.Request.Method != http.MethodHead {
		g.Status(http.StatusMethodNotAllowed)
		return
	}
	if g.Request.URL.Path != "/" || hostOf(g.Request.Host) != state.address.String() {
		sendToThePage(g, state)
		return
	}
	showPage(g, page{Welcome: welcomeWords(c.welcome()), Connected: state.isAdmitted(computer)})
}

// hostOf is a Host header without its port.
func hostOf(hostPort string) string {
	if host, _, err := net.SplitHostPort(hostPort); err == nil {
		return host
	}
	return hostPort
}

// accept lets the asking guest through: only the computer that pressed
// Connect, by the address it asked from.
func (c *controller) accept(g *gin.Context) {
	computer, _, ok := c.guestOf(g)
	if !ok {
		g.Status(http.StatusNotFound)
		return
	}
	if err := c.gate.Admit(computer); err != nil {
		g.String(http.StatusServiceUnavailable, "This network cannot take another device just now.")
		return
	}
	showPage(g, page{Connected: true})
}
