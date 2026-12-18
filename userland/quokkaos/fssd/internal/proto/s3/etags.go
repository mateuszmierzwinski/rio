package s3

import (
	"sync"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// etagCache is the MD5 ETags of objects this process wrote (PutObject,
// CopyObject, CompleteMultipartUpload), keyed by bucket and key and valid
// while the file keeps the size and modification time it had then.
//
// The choice: a Tree has no metadata store, and hashing a file on every
// GET or listing would be far too slow on the board. So an object written
// over S3 answers its true MD5 ETag (what S3 clients compare against what
// they sent) for as long as this process remembers it, and every other
// file — written over FTP or WebDAV, changed since, or after a restart —
// a stable ETag of its size and modification time (stableETag). Bounded:
// past max entries the oldest half is forgotten.
type etagCache struct {
	mu    sync.Mutex // protects m and clock
	m     map[string]etagEntry
	max   int
	clock uint64
}

// newETagCache is an empty cache of at most maxEntries objects.
func newETagCache(maxEntries int) etagStore {
	return &etagCache{m: make(map[string]etagEntry), max: maxEntries}
}

func cacheKey(bucket, key string) string { return bucket + "\x00" + key }

func (c *etagCache) get(bucket, key string, info fsys.Info) string {
	c.mu.Lock()
	defer c.mu.Unlock()
	e, ok := c.m[cacheKey(bucket, key)]
	if ok && e.size == info.Size && e.mod.Equal(info.ModTime) {
		return e.etag
	}
	return stableETag(info)
}

func (c *etagCache) put(bucket, key string, info fsys.Info, etag string) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(c.m) >= c.max {
		c.evictOldestHalf()
	}
	c.clock++
	c.m[cacheKey(bucket, key)] = etagEntry{size: info.Size, mod: info.ModTime, etag: etag, stamp: c.clock}
}

func (c *etagCache) forget(bucket, key string) {
	c.mu.Lock()
	defer c.mu.Unlock()
	delete(c.m, cacheKey(bucket, key))
}

// evictOldestHalf drops the entries older than the median stamp; the
// caller holds mu.
func (c *etagCache) evictOldestHalf() {
	cut := c.clock - uint64(len(c.m)/2)
	for k, e := range c.m {
		if e.stamp <= cut {
			delete(c.m, k)
		}
	}
}
