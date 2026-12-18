package compose

import (
	"net/http"
	"time"
)

// PanelServer is the panel's http.Server: how long a client may take.
// Transfers (downloads and uploads) extend their own deadlines as they make
// progress, so these limits cut off a slow or idle client — slowloris —
// without capping the size of a file.
func PanelServer(h http.Handler) *http.Server {
	return &http.Server{
		Handler:           h,
		ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout:       30 * time.Second,
		WriteTimeout:      30 * time.Second,
		IdleTimeout:       60 * time.Second,
		MaxHeaderBytes:    16 << 10,
	}
}
