# Sourced by setup.sh and the build scripts (as root in WSL): makes ~/es the
# project root (the folder holding build.sh, port, EternalSonataReprise,
# rexglue-sdk and deps; ES_ROOT overrides it) through a bind mount. The payload SDK's wrappers
# resolve their own path with readlink -f and break on the space in the real
# path; a symlink would resolve back to it, a bind mount does not. The mount
# lasts until WSL shuts down, and is made again on the next build.
es_mount() {
    local here src dst="$HOME/es"
    here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
    src=${ES_ROOT:-$(cd -- "$here/../.." && pwd)}
    [[ -L $dst ]] && rm -f "$dst"
    mkdir -p "$dst"
    mountpoint -q "$dst" || mount --bind "$src" "$dst"
}
es_mount
