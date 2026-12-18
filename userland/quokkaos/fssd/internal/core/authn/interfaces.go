// Package authn is the auth.Authenticator every protocol signs callers in
// through: bcrypt checks with a keyed success cache, S3 key lookup, and one
// lockout shared by all protocols (a password guessed over FTP and over
// WebDAV counts against the same limit).
package authn

import "time"

// Hasher checks a password against a bcrypt hash.
type Hasher interface {
	Compare(hash, password string) error
}

// Credentials is the accounts' side (accounts.Credentials satisfies it).
type Credentials interface {
	PasswordHash(name string) (hash string, admin bool, ok bool)
	S3Secret(accessKey string) (user string, admin bool, secret []byte, ok bool)
}

// Clock is the time the lockout and the cache are measured by.
type Clock interface {
	Now() time.Time
}
