package pattern

// charClass is one [:name:] character class.
type charClass interface {
	has(c byte) bool
}
