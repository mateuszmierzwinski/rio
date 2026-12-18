package uploads

import "time"

// Policy is the uploads' limits.
type Policy struct {
	ChunkSize  int64
	Expiry     time.Duration
	MaxPerUser int
	MaxTotal   int
}

// DefaultPolicy is the upload policy: 8 MiB chunks, 24 hours to finish, 8 at
// once per user, 64 in all.
func DefaultPolicy() Policy {
	return Policy{ChunkSize: 8 << 20, Expiry: 24 * time.Hour, MaxPerUser: 8, MaxTotal: 64}
}

// Record is one upload in progress as it is journalled. Received is a
// bitset of the chunks that have arrived, one bit per chunk.
type Record struct {
	ID        string    `json:"id"`
	User      string    `json:"user"`
	Share     string    `json:"share"`
	Path      string    `json:"path"`
	Size      int64     `json:"size"`
	ChunkSize int64     `json:"chunk_size"`
	Received  []uint64  `json:"received"`
	Created   time.Time `json:"created"`
}

// Range is bytes Start..End inclusive.
type Range struct {
	Start int64
	End   int64
}

// Status is an upload as the uploader sees it.
type Status struct {
	ID        string
	Share     string
	Path      string
	Size      int64
	ChunkSize int64
	// Received is the bytes that have arrived; Ranges is where.
	Received int64
	Ranges   []Range
	Complete bool
	Expires  time.Time
}
