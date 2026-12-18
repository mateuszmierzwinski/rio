package syntax

// Config tunes a parser.
type Config struct {
	// MaxDepth bounds nesting: compound commands inside compound commands,
	// substitutions inside substitutions. 0 means defaultMaxDepth.
	MaxDepth int
	// Interactive makes a here-document still open at the end of the input
	// incomplete (read another line) rather than delimited by end-of-file.
	Interactive bool
	// Line is the number of the first line (0 means 1), for text that
	// starts part-way through a script, as eval's does.
	Line int
}

// defaultMaxDepth is deep enough for any script a person writes and shallow
// enough that hostile input cannot exhaust the stack or the heap.
const defaultMaxDepth = 200

// tokenKind is what a token is.
type tokenKind int

const (
	tokEOF tokenKind = iota
	tokNewline
	tokWord
	tokIONumber
	tokOp
)

// token is one lexeme. A word that is a single unquoted literal also
// carries that text in lit, which is how reserved words, names and
// assignments are recognised.
type token struct {
	kind  tokenKind
	op    string
	word  *Word
	lit   string
	isLit bool
	raw   string
	line  int
}

// hereDocReq is a here-document whose body is still to be read, after the
// end of the line its operator is on.
type hereDocReq struct {
	redir  *Redirect
	delim  string
	quoted bool
	strip  bool
	line   int
}

// openConstruct is a construct being parsed, named in an end-of-file error.
type openConstruct struct {
	word string
	line int
}

// shared is the state a parser shares with the parsers it starts for
// backquotes and here-document bodies.
type shared struct {
	depth    int
	warnings []string
}

// wordMode is where a word is being read, which decides what ends it and
// what a quote or backslash means there.
type wordMode int

const (
	modeUnquoted       wordMode = iota // an ordinary word
	modeDouble                         // inside "…"
	modeParamArg                       // the word of an unquoted ${x-word}
	modeParamArgDouble                 // the word of a ${x-word} inside "…"
	modeHereDoc                        // an unquoted here-document body or $((…))
)
