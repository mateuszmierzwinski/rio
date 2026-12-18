package s3

import (
	"strconv"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

func TestETagCache(t *testing.T) {
	c := newETagCache(4)
	info := fsys.Info{Size: 3, ModTime: time.Unix(100, 0)}
	c.put("b", "k", info, "md5")
	if c.get("b", "k", info) != "md5" {
		t.Fatal("cached ETag not answered")
	}
	changed := fsys.Info{Size: 3, ModTime: time.Unix(101, 0)}
	if c.get("b", "k", changed) != stableETag(changed) {
		t.Fatal("a changed file kept its old ETag")
	}
	if c.get("other", "k", info) != stableETag(info) {
		t.Fatal("ETag leaked across buckets")
	}
	c.forget("b", "k")
	if c.get("b", "k", info) != stableETag(info) {
		t.Fatal("forget did not")
	}
}

func TestETagCacheBounded(t *testing.T) {
	c := newETagCache(10).(*etagCache)
	info := fsys.Info{Size: 1, ModTime: time.Unix(1, 0)}
	for i := range 100 {
		c.put("b", strconv.Itoa(i), info, "e")
	}
	if len(c.m) > 10 {
		t.Fatalf("cache holds %d entries", len(c.m))
	}
	if c.get("b", "99", info) != "e" {
		t.Fatal("newest entry evicted")
	}
}

func BenchmarkETagCacheGet(b *testing.B) {
	c := newETagCache(1000)
	info := fsys.Info{Size: 1, ModTime: time.Unix(1, 0)}
	c.put("b", "k", info, "e")
	for b.Loop() {
		_ = c.get("b", "k", info)
	}
}
