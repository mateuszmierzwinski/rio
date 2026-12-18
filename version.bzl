"""RIO's version series — one MAJOR.MINOR for every project in this repository.

A full version is MAJOR.MINOR.BUILD (CLAUDE.md, Versioning):

  MAJOR  backward-incompatible changes and major milestones; the operator's
         call, never raised by an agent on its own.
  MINOR  features added, removed or modified — the day-to-day number.
  BUILD  the unix timestamp of the build (Bazel's {BUILD_TIMESTAMP} in a
         --stamp build), so it is never chosen by hand.

Carried over from $MONOREPO's MONOREPO_VERSION (1.1) when minikern and
QuokkaOS moved here on 2026-12-17, so their version numbers keep ascending.
"""

RIO_VERSION = "1.1"
