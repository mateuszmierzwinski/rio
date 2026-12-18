package strftime

import "time"

// spec is one parsed conversion: its flags, width and letter.
type spec struct {
	pad    byte // '-' none, '_' spaces, '0' zeros; 0 for the conversion's own
	upper  bool // ^
	swap   bool // #
	width  int  // 0 for the conversion's own
	colons int  // %:z and its kin
	verb   byte
}

// The kinds of conversion.
type (
	// numConv is a number, padded to width with zeros (or spaces).
	numConv struct {
		value  func(t time.Time) int64
		width  int
		spaces bool
	}
	// textConv is a word Go's layout prints (Mon, January, PM, UTC).
	textConv struct {
		layout string
		lower  bool
	}
	// compositeConv is a fixed format of other conversions (%T, %c, %D …).
	compositeConv struct{ format string }
	// zoneConv is %z and its colon forms.
	zoneConv struct{}
	// nanoConv is %N: nanoseconds, or with a width the first digits of them.
	nanoConv struct{}
	// literalConv is a fixed character (%n %t %%).
	literalConv struct{ text string }
)
