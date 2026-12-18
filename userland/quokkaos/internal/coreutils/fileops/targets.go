package fileops

import (
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// planTransfers turns cp's, mv's, ln's or install's operands into source
// and destination pairs, as GNU reads them: -t DIR takes every operand as
// a source, -T exactly one source and one destination, otherwise the last
// operand is the destination, a directory when it is one or when there are
// several sources. A wrong count is reported; ok is false then.
func planTransfers(env *coreutils.Env, name string, operands []string, t targetSpec) ([]transfer, bool) {
	if t.targetDir != "" && t.noTargetDir {
		return refusePlan(env, name, "cannot combine --target-directory (-t) and --no-target-directory (-T)")
	}
	if t.targetDir != "" {
		return planIntoDir(env, name, operands, t.targetDir)
	}
	switch {
	case len(operands) == 0:
		return refusePlan(env, name, "missing file operand")
	case len(operands) == 1:
		return refusePlan(env, name, "missing destination file operand after "+coreutils.QuoteAlways(operands[0]))
	}
	last, sources := operands[len(operands)-1], operands[:len(operands)-1]
	if t.noTargetDir {
		if len(operands) > 2 {
			return refusePlan(env, name, "extra operand "+coreutils.QuoteAlways(operands[2]))
		}
		return []transfer{{src: operands[0], dst: last}}, true
	}
	if len(sources) > 1 || isDirAt(env.FS, last, t.noDeref) {
		return planIntoDir(env, name, sources, last)
	}
	return []transfer{{src: sources[0], dst: last}}, true
}

// planIntoDir is each source going into directory dir under its own name.
func planIntoDir(env *coreutils.Env, name string, sources []string, dir string) ([]transfer, bool) {
	if len(sources) == 0 {
		return refusePlan(env, name, "missing file operand")
	}
	if !isDirAt(env.FS, dir, false) {
		failPlain(env, name, "target "+coreutils.QuoteAlways(dir)+" is not a directory")
		return nil, false
	}
	plan := make([]transfer, 0, len(sources))
	for _, s := range sources {
		plan = append(plan, transfer{src: s, dst: joinPath(dir, baseName(s))})
	}
	return plan, true
}

// refusePlan reports a wrong operand count and refuses the plan.
func refusePlan(env *coreutils.Env, name, msg string) ([]transfer, bool) {
	usageFail(env, name, msg)
	return nil, false
}
