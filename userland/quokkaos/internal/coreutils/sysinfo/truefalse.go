package sysinfo

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// trueTool does nothing, successfully; its arguments are ignored.
type trueTool struct{}

func (trueTool) Run(context.Context, *coreutils.Env, []string) int { return 0 }

// falseTool does nothing, unsuccessfully; its arguments are ignored.
type falseTool struct{}

func (falseTool) Run(context.Context, *coreutils.Env, []string) int { return 1 }
