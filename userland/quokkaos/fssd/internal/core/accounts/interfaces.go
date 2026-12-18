// Package accounts is fssd's users: who exists, who is an administrator,
// their password hashes and their S3 keys, and the one-shot first-run setup
// that creates the first administrator.
//
// Passwords exist only as bcrypt hashes (Hasher). An S3 secret is generated
// here, sealed (Sealer) before it is stored, and returned in plain exactly
// once — in the answer to the creation or rotation that made it.
package accounts

// Hasher hashes and checks passwords (adapters/passwords).
type Hasher interface {
	Hash(password string) (string, error)
	Compare(hash, password string) error
}

// Sealer seals secrets at rest (lib/sealed's Box satisfies it).
type Sealer interface {
	Seal(plaintext, aad []byte) (string, error)
	Open(token string, aad []byte) ([]byte, error)
}

// Service manages the accounts.
type Service interface {
	// NeedsSetup reports whether no administrator exists yet.
	NeedsSetup() bool
	// Setup creates the first administrator. Once any administrator exists
	// it answers ErrSetupDone, whatever it is given — it cannot be replayed.
	Setup(name, password string) (Created, error)
	// Create adds a user.
	Create(name, password string, admin bool) (Created, error)
	List() []UserInfo
	Get(name string) (UserInfo, bool)
	// ChangePassword is a user changing their own password: current must match.
	ChangePassword(name, current, next string) error
	// ResetPassword is an administrator setting someone's password.
	ResetPassword(name, next string) error
	// SetAdmin grants or revokes administration; the last administrator
	// cannot be demoted.
	SetAdmin(name string, admin bool) error
	// Delete removes a user and their grants; never the last administrator.
	Delete(name string) error
	// RotateS3 replaces a user's S3 key pair and returns the new one.
	RotateS3(name string) (S3Credentials, error)
	Credentials
}

// Credentials is what the Authenticator needs from the accounts.
type Credentials interface {
	// PasswordHash is a user's bcrypt hash and admin flag.
	PasswordHash(name string) (hash string, admin bool, ok bool)
	// S3Secret is the owner and opened secret of an access key. The caller
	// zeroes the secret after one use.
	S3Secret(accessKey string) (user string, admin bool, secret []byte, ok bool)
}
