// Package web is the panel's browser side: two HTML shells, plain ES2020
// modules and the admin theme's CSS, fonts and icons, embedded into the
// binary. No build step: what is here is what is served.
package web

import (
	"embed"
	"io/fs"
)

//go:embed app.html login.html static
var files embed.FS

// FS is the panel's assets.
func FS() fs.FS { return files }
