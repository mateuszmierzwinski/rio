package shares

import "mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"

// Protocol names a way in.
type Protocol string

// The protocols fssd serves.
const (
	HTTP   Protocol = "http"
	FTP    Protocol = "ftp"
	TFTP   Protocol = "tftp"
	S3     Protocol = "s3"
	WebDAV Protocol = "webdav"
)

// View is a share as a caller sees it.
type View struct {
	Name string
	Perm fsys.Perm
}
