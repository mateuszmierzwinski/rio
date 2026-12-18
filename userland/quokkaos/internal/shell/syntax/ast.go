package syntax

// Stmt is one statement of a list: an and-or list, run in the background
// when it ended with `&`.
type Stmt struct {
	AndOr      *AndOr
	Background bool
	Line       int
}

// AndOr is pipelines joined by && and ||; Ops[i] joins Pipelines[i] and
// Pipelines[i+1].
type AndOr struct {
	Pipelines []*Pipeline
	Ops       []string
}

// Pipeline is commands joined by |, its status negated by a leading !.
type Pipeline struct {
	Negated bool
	Cmds    []Command
	Line    int
}

// Command is a SimpleCommand, a CompoundCommand or a FuncDecl.
type Command interface{ Accept(v CommandVisitor) error }

// SimpleCommand is assignments, words and redirections.
type SimpleCommand struct {
	Assigns []*Assign
	Args    []*Word
	Redirs  []*Redirect
	Line    int
}

// Assign is NAME=value.
type Assign struct {
	Name  string
	Value *Word
}

// CompoundCommand is a grouping or control construct and the redirections
// that apply to all of it.
type CompoundCommand struct {
	Body   Compound
	Redirs []*Redirect
	Line   int
}

// FuncDecl is `name() body`.
type FuncDecl struct {
	Name string
	Body *CompoundCommand
	Line int
}

// Accept tells v this is a simple command.
func (c *SimpleCommand) Accept(v CommandVisitor) error { return v.VisitSimple(c) }

// Accept tells v this is a compound command.
func (c *CompoundCommand) Accept(v CommandVisitor) error { return v.VisitCompound(c) }

// Accept tells v this is a function definition.
func (c *FuncDecl) Accept(v CommandVisitor) error { return v.VisitFuncDecl(c) }

// Compound is the body of a CompoundCommand.
type Compound interface{ Accept(v CompoundVisitor) error }

// BraceGroup is { list; }.
type BraceGroup struct{ Stmts []*Stmt }

// Subshell is ( list ).
type Subshell struct{ Stmts []*Stmt }

// IfClause is if/elif branches, tried in order, and an optional else.
type IfClause struct {
	Branches []*CondBranch
	Else     []*Stmt
}

// CondBranch is a condition and the body it guards.
type CondBranch struct {
	Cond, Body []*Stmt
}

// ForClause is `for Var [in Items]; do Body; done`; without `in` it
// iterates the positional parameters.
type ForClause struct {
	Var    string
	Items  []*Word
	InList bool
	Body   []*Stmt
}

// LoopClause is a while loop, or an until loop when Until is set.
type LoopClause struct {
	Until      bool
	Cond, Body []*Stmt
}

// CaseClause is `case Word in items esac`.
type CaseClause struct {
	Word  *Word
	Items []*CaseItem
}

// CaseItem is patterns joined by | and the body run when one matches.
type CaseItem struct {
	Patterns []*Word
	Body     []*Stmt
}

// Accept tells v this is a brace group.
func (c *BraceGroup) Accept(v CompoundVisitor) error { return v.VisitBraceGroup(c) }

// Accept tells v this is a subshell.
func (c *Subshell) Accept(v CompoundVisitor) error { return v.VisitSubshell(c) }

// Accept tells v this is an if clause.
func (c *IfClause) Accept(v CompoundVisitor) error { return v.VisitIf(c) }

// Accept tells v this is a for loop.
func (c *ForClause) Accept(v CompoundVisitor) error { return v.VisitFor(c) }

// Accept tells v this is a while or until loop.
func (c *LoopClause) Accept(v CompoundVisitor) error { return v.VisitLoop(c) }

// Accept tells v this is a case clause.
func (c *CaseClause) Accept(v CompoundVisitor) error { return v.VisitCase(c) }

// RedirOp is a redirection operator.
type RedirOp int

// The redirection operators.
const (
	RedirIn         RedirOp = iota // <
	RedirOut                       // >
	RedirAppend                    // >>
	RedirClobber                   // >|
	RedirReadWrite                 // <>
	RedirDupIn                     // <&
	RedirDupOut                    // >&
	RedirHereDoc                   // <<
	RedirHereDocTab                // <<-
)

// Redirect is one redirection. Fd is -1 when no number was written (the
// operator's default: 0 for input, 1 for output). For a here-document,
// Target is the delimiter and HereDoc the body.
type Redirect struct {
	Fd      int
	Op      RedirOp
	Target  *Word
	HereDoc *Word
	Line    int
}

// Word is one shell word: its parts, before expansion.
type Word struct{ Parts []WordPart }

// WordPart is one piece of a word.
type WordPart interface{ Accept(v WordPartVisitor) error }

// Lit is unquoted literal text.
type Lit struct{ Value string }

// Quoted is text taken literally: single-quoted, or escaped by a backslash.
type Quoted struct{ Value string }

// DoubleQuoted is "…": its parts expand but are not split or globbed.
type DoubleQuoted struct{ Parts []WordPart }

// ParamOp is what a parameter expansion does with the value.
type ParamOp int

// The parameter expansion forms.
const (
	ParamPlain          ParamOp = iota // $x ${x}
	ParamLength                        // ${#x}
	ParamDefault                       // ${x-w} ${x:-w}
	ParamAssign                        // ${x=w} ${x:=w}
	ParamAlternate                     // ${x+w} ${x:+w}
	ParamError                         // ${x?w} ${x:?w}
	ParamTrimPrefix                    // ${x#p}
	ParamTrimPrefixLong                // ${x##p}
	ParamTrimSuffix                    // ${x%p}
	ParamTrimSuffixLong                // ${x%%p}
	ParamBad                           // a ${…} this shell cannot expand: an error when it runs, as in bash
)

// ParamExp is a parameter expansion. Colon is the `:` of `${x:-w}`, which
// makes an empty value count as unset.
type ParamExp struct {
	Name  string
	Op    ParamOp
	Colon bool
	Arg   *Word
}

// CmdSubst is $(…) or `…`.
type CmdSubst struct{ Stmts []*Stmt }

// ArithExp is $((…)); Expr is expanded, then evaluated.
type ArithExp struct{ Expr *Word }

// Accept tells v this is literal text.
func (p *Lit) Accept(v WordPartVisitor) error { return v.VisitLit(p) }

// Accept tells v this is quoted text.
func (p *Quoted) Accept(v WordPartVisitor) error { return v.VisitQuoted(p) }

// Accept tells v this is a double-quoted part.
func (p *DoubleQuoted) Accept(v WordPartVisitor) error { return v.VisitDoubleQuoted(p) }

// Accept tells v this is a parameter expansion.
func (p *ParamExp) Accept(v WordPartVisitor) error { return v.VisitParam(p) }

// Accept tells v this is a command substitution.
func (p *CmdSubst) Accept(v WordPartVisitor) error { return v.VisitCmdSubst(p) }

// Accept tells v this is an arithmetic expansion.
func (p *ArithExp) Accept(v WordPartVisitor) error { return v.VisitArith(p) }

// Literal is the word's text when it is a single unquoted literal — what a
// command name usually is.
func (w *Word) Literal() (string, bool) { return literal(w) }
