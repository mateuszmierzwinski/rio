package fileinfo

// entryOrder is one of ls's sort keys: whether a sorts before b.
type entryOrder interface {
	less(a, b *lsEntry) bool
}
