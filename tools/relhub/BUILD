# gazelle:prefix mattmierzwinski.com/rio/tools/relhub

# relhub: the release hub (relhubd), the publisher's tool (relsign) and the
# board's client (rio-get). Programs are published to the hub with a
# signature made by the publisher; the board installs and updates them from
# it and trusts only the keys it holds, never the hub (README.md).
#
# Standard library only. BUILD files here are hand-maintained; gazelle is
# never run (ORG.md §3).
package(default_visibility = ["//tools/relhub:__subpackages__"])

exports_files(["go.mod"])
