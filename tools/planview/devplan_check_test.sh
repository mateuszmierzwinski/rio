#!/bin/sh
# Fails when docs/plan/devplan.csv does not validate (`planview -check`).
set -eu
exec "$1" -check "$2"
