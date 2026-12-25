#!/bin/bash
# The gate for RetroWP on the Enlightenment libraries (M39): `make efl` and
# host/tools/efl/gate.sh, in a rootless podman container with no network,
# so this PC needs neither EFL nor a free display. Screenshots and the
# program's log go in build/eflgate.
#
#   host/tools/ci_efl.sh           the image is built the first time
#   EFL_ASAN=1 host/tools/ci_efl.sh    with the address sanitizer
set -uo pipefail
R=$(cd "$(dirname "$0")/../.." && pwd)
RP=$(cd "${RETROPLAT:-$R/../retroplat}" && pwd) || exit 1
IMAGE=${EFL_IMAGE:-localhost/retrowp-efl}
command -v podman >/dev/null || { echo "EFL: SKIPPED (no podman)"; exit 0; }
podman image exists "$IMAGE" || podman build -t "$IMAGE" "$R/host/tools/efl" || exit 1
OUT=$R/build/eflgate
rm -rf "$OUT"; mkdir -p "$OUT"
podman run --rm --init --network none --security-opt label=disable \
    -v "$R:$R" -v "$RP:$RP" -w "$R" -e EFL_ASAN="${EFL_ASAN:-}" \
    "$IMAGE" bash host/tools/efl/gate.sh "$RP" "$OUT"
