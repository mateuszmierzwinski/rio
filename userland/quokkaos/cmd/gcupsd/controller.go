package main

import (
	"crypto/subtle"
	"net"
	"net/http"
	"strings"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

const adminScheme = "Local "

// controller is the service's door: IPP requests posted over HTTP, each
// handed to its operation, as CUPS's own tools and libraries send them.
type controller struct {
	operations map[uint16]operation
	tokens     tokenSource
}

func newController(operations map[uint16]operation, tokens tokenSource) *controller {
	return &controller{operations: operations, tokens: tokens}
}

// plug puts the door on a server: every path takes a posted request (CUPS
// posts to /, /printers/<name>, /jobs and /admin).
func (c *controller) plug(router gin.IRoutes) {
	router.POST("/*path", c.serve)
}

// serve reads one request and writes its answer. What is not IPP gets an
// HTTP error; what is IPP always gets an IPP answer.
func (c *controller) serve(g *gin.Context) {
	if !strings.HasPrefix(g.GetHeader("Content-Type"), "application/ipp") {
		g.String(http.StatusBadRequest, errNotIPP.Error())
		return
	}
	request, err := ipp.Decode(g.Request.Body)
	if err != nil {
		g.String(http.StatusBadRequest, err.Error())
		return
	}
	answer := refusal(request, ipp.StatusOperationNotKnown, "this service does not know the operation")
	if op, known := c.operations[request.Code]; known {
		answer = op.Serve(g.Request.Context(), request, c.callOf(g))
	}
	g.Data(http.StatusOK, "application/ipp", answer.Encode())
}

// callOf gathers what comes with a request: its document, whether it is
// the administrator's, and the address the program reached the service at.
func (c *controller) callOf(g *gin.Context) call {
	return call{document: g.Request.Body, admin: c.isAdmin(g), host: g.Request.Host}
}

// isAdmin says whether a request comes from this machine and carries the
// administrator's word: the token only root can read.
func (c *controller) isAdmin(g *gin.Context) bool {
	host, _, err := net.SplitHostPort(g.Request.RemoteAddr)
	if err != nil || !net.ParseIP(host).IsLoopback() {
		return false
	}
	given, isLocal := strings.CutPrefix(g.GetHeader("Authorization"), adminScheme)
	token := c.tokens.Token()
	return isLocal && token != "" && subtle.ConstantTimeCompare([]byte(given), []byte(token)) == 1
}
