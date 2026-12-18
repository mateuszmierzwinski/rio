package sealed

// Box seals and opens secrets with AES-256-GCM.
type Box interface {
	// Seal encrypts plaintext under a fresh random nonce, binding aad
	// (associated data: what the secret is, e.g. its name) so the token only
	// opens under the same aad. Answers base64(nonce||ciphertext||tag).
	Seal(plaintext, aad []byte) (string, error)
	// Open reverses Seal, failing on any tamper or a different aad.
	Open(token string, aad []byte) ([]byte, error)
	// Encrypt is Seal with no associated data.
	Encrypt(plaintext []byte) (string, error)
	// Decrypt is Open with no associated data.
	Decrypt(token string) ([]byte, error)
}
