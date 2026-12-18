package service

// Policy bounds what a client may do. The protocol has no authentication,
// so these limits — and the transport's address allowlist — are what stand
// between the LAN and the exported directory.
type Policy struct {
	ReadOnly   bool  // refuse every operation that changes the tree
	MaxFile    int64 // the largest a file may be made by WRITE or TRUNCATE
	MaxEntries int   // the most entries a directory may have to be listed
}

// DefaultPolicy is read-write with bounds a board's use never reaches.
func DefaultPolicy() Policy {
	return Policy{MaxFile: 4 << 30, MaxEntries: 100000}
}
