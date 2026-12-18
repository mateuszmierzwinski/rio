package sessions

import (
	"crypto/sha256"
	"encoding/base64"
	"strings"
)

// tokenBytes is a token's entropy: 256 bits.
const tokenBytes = 32

// tokenChars is the base64url alphabet a token is written in.
const tokenChars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_"

// tokenLen is a token's length once base64url-encoded without padding.
var tokenLen = base64.RawURLEncoding.EncodedLen(tokenBytes)

// TokenShapeOK reports whether s could be a token this store issued; any
// other cookie value is rejected before it is hashed or looked up.
func TokenShapeOK(s string) bool {
	if len(s) != tokenLen {
		return false
	}
	return strings.Trim(s, tokenChars) == ""
}

// digest is the table key of a token.
func digest(token string) [sha256.Size]byte {
	return sha256.Sum256([]byte(token))
}
