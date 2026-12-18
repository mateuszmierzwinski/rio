package api

import (
	"net/http"

	"github.com/gin-gonic/gin"
)

// setSessionCookie gives the browser its session token.
func setSessionCookie(c *gin.Context, token string) {
	writeSessionCookie(c, token, 0)
}

// clearSessionCookie removes it.
func clearSessionCookie(c *gin.Context) {
	writeSessionCookie(c, "", -1)
}

// writeSessionCookie sets the session cookie to value: HttpOnly (no script
// reads it), SameSite=Strict (no other site's request carries it), Secure
// whenever the request itself came over TLS. The panel is served over plain
// HTTP on the LAN (the board has no certificate), and a Secure cookie would
// never be sent back there, so Secure follows the connection rather than
// being forced on.
func writeSessionCookie(c *gin.Context, value string, maxAge int) {
	// nosemgrep: go.lang.security.audit.net.cookie-missing-secure.cookie-missing-secure
	http.SetCookie(c.Writer, &http.Cookie{ // #nosec G124 -- Secure is set whenever the request is TLS; plain-HTTP LAN panel otherwise
		Name: sessionCookie, Value: value, Path: "/", MaxAge: maxAge, HttpOnly: true,
		SameSite: http.SameSiteStrictMode, Secure: c.Request.TLS != nil,
	})
}

// presentedToken is the session token the request carries, if any.
func presentedToken(c *gin.Context) string {
	t, err := c.Cookie(sessionCookie)
	if err != nil {
		return ""
	}
	return t
}
