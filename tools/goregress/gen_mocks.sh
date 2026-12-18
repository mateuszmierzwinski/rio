#!/usr/bin/env bash
# gen_mocks.sh — regenerate goregress's gomock mocks (CLAUDE.md Rule 17).
#
# mockgen comes from Bazel (@org_uber_go_mock//mockgen), never from PATH. The
# generated mocks are committed; rerun this whenever an interface in
# internal/core/regress/interfaces.go changes (Rule 17.3).
set -euo pipefail

PROJECT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$PROJECT/../.." && pwd)"
MOCKGEN="$(cd "$REPO_ROOT" && bazel run --run_under=echo @org_uber_go_mock//mockgen 2>/dev/null | tail -1)"

"$MOCKGEN" -source="$PROJECT/internal/core/regress/interfaces.go" \
	-destination="$PROJECT/internal/core/regress/mocks/mocks.go" \
	-package=mocks
echo "gen_mocks: internal/core/regress/mocks/mocks.go"
