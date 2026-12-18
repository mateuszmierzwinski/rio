// Package auth is the contract every protocol signs a caller in through.
// One Authenticator serves all of them, so a lockout earned over FTP holds
// over WebDAV too, and no protocol keeps passwords of its own.
package auth

import "context"

// Authenticator checks who a caller is.
//
// from is the caller's address ("192.168.1.5", no port): failures are counted
// per address and per user, and a locked-out pair answers ErrLocked without
// checking the password at all. A wrong user and a wrong password are the
// same ErrDenied, so a caller cannot learn which names exist.
type Authenticator interface {
	// Password checks a user name and password (HTTP panel, FTP, WebDAV).
	// Checks repeated within a short time are answered from a keyed cache
	// rather than bcrypt again (WebDAV sends the password with every request),
	// and the cache never holds the password itself.
	Password(ctx context.Context, user, password, from string) (Principal, error)
	// S3Key looks up an S3 access key: whose it is and its secret, so the
	// caller can check a request's signature. The caller zeroes Secret once
	// the signature is checked (Rule 22), and reports the outcome back
	// through S3Failed so a forged signature counts as a failure.
	S3Key(ctx context.Context, accessKey, from string) (Principal, Secret, error)
	// S3Failed records a request whose signature did not match.
	S3Failed(ctx context.Context, accessKey, from string)
}
