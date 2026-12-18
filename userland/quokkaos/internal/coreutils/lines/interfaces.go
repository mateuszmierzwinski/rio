package lines

// lineSelector is nl's body numbering style: which lines get a number.
type lineSelector interface {
	selects(line string) bool
}
