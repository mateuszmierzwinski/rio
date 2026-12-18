package passwords

// Hasher is what this adapter offers: the accounts service hashes, the
// Authenticator compares.
type Hasher interface {
	Hash(password string) (string, error)
	Compare(hash, password string) error
}
