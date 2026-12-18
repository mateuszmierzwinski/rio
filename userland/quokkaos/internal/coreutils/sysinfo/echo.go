package sysinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/printfmt"
)

// echoTool prints its operands, as GNU echo: leading words made only of
// -n (no newline), -e (escapes) and -E (no escapes) are options; anything
// else, including an unknown option, is printed. With -e, \c ends all
// output, the newline included.
type echoTool struct{}

func (echoTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	return emit(env, "echo", printfmt.Echo(args))
}
