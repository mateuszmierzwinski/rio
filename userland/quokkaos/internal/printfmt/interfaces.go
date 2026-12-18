package printfmt

// verb renders one conversion of printf, taking what arguments it needs
// from f; it reports whether its argument was valid.
type verb interface {
	render(f *formatter, spec convSpec) bool
}
