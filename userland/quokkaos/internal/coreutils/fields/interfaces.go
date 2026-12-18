package fields

// keyComparer orders two sort keys of one kind (text, -n, -g, -h, -M, -V);
// f carries the text transformations (-f, -d, -i) the text kind applies.
type keyComparer interface {
	Compare(a, b string, f keyFlags) int
}

// itemSet is what shuf draws from: its input lines, its -e arguments, or
// the numbers of an -i range, which are never all held in memory.
type itemSet interface {
	Len() uint64
	Item(i uint64) string
}
