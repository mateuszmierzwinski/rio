// Package codec is QuokkaOS's encoders, checksums and dumps, GNU coreutils
// style: base64 and base32; the digest commands md5sum, sha1sum, sha224sum,
// sha256sum, sha384sum and sha512sum; cksum (the POSIX CRC); sum (BSD and
// System V); and od. Everything streams, so endless or huge input needs no
// more memory than a line or a read buffer.
//
// b2sum is left out: the standard library has no BLAKE2, and the commands
// take no third-party modules.
package codec

import (
	"crypto/md5"  // #nosec G501 -- md5sum is the MD5 command; nothing here trusts it for security
	"crypto/sha1" // #nosec G505 -- sha1sum likewise
	"crypto/sha256"
	"crypto/sha512"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Tools is the package's commands by name.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"base64":    baseTool{name: "base64", codec: b64codec{}},
		"base32":    baseTool{name: "base32", codec: b32codec{}},
		"md5sum":    hashTool{name: "md5sum", tag: "MD5", newHash: md5.New},
		"sha1sum":   hashTool{name: "sha1sum", tag: "SHA1", newHash: sha1.New},
		"sha224sum": hashTool{name: "sha224sum", tag: "SHA224", newHash: sha256.New224},
		"sha256sum": hashTool{name: "sha256sum", tag: "SHA256", newHash: sha256.New},
		"sha384sum": hashTool{name: "sha384sum", tag: "SHA384", newHash: sha512.New384},
		"sha512sum": hashTool{name: "sha512sum", tag: "SHA512", newHash: sha512.New},
		"cksum":     cksumTool{},
		"sum":       sumTool{},
		"od":        odTool{},
	}
}
