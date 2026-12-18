package syntax

// CommandVisitor is told which kind of command a Command is.
type CommandVisitor interface {
	VisitSimple(c *SimpleCommand) error
	VisitCompound(c *CompoundCommand) error
	VisitFuncDecl(c *FuncDecl) error
}

// CompoundVisitor is told which construct a Compound is.
type CompoundVisitor interface {
	VisitBraceGroup(c *BraceGroup) error
	VisitSubshell(c *Subshell) error
	VisitIf(c *IfClause) error
	VisitFor(c *ForClause) error
	VisitLoop(c *LoopClause) error
	VisitCase(c *CaseClause) error
}

// WordPartVisitor is told which kind of part a WordPart is.
type WordPartVisitor interface {
	VisitLit(p *Lit) error
	VisitQuoted(p *Quoted) error
	VisitDoubleQuoted(p *DoubleQuoted) error
	VisitParam(p *ParamExp) error
	VisitCmdSubst(p *CmdSubst) error
	VisitArith(p *ArithExp) error
}
