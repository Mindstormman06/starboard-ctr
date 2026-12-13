#!/usr/bin/env bash
# ccache launcher for the whole-AOT shards compiled with GCC PGO.
#
# Without it ccache (4.14) never stored these shards and every "use" build
# recompiled all 256:
# - it refuses -fprofile-partial-training ("unsupported compiler option");
# - with -fprofile-prefix-path it looks for the .gcda under the wrong name,
#   does not find it and gives up ("no profile data file found").
# Here the PGO flags are removed from the command line that ccache sees and
# are put back in a compiler wrapper. The wrapper's content (flags + version
# of the real GCC) is what ccache compares (compiler_check=content), and the
# object's .gcda is added to the hash (CCACHE_EXTRAFILES), so a new profile
# invalidates only the shards whose .gcda changed.
#
#   ccache-pgo.sh <directory of the .gcda files> <compiler> <arguments...>
# The working directory is the build tree (-fprofile-prefix-path), as in
# Ninja; the .gcda is named
# <object without extension, with / replaced by #>.gcda.
set -eu
profile_dir=$1 compiler=$2
shift 2

args=() pgo=() object= previous=
for arg in "$@"; do
    case $arg in
        -fprofile-use=* | -fprofile-prefix-path=* | -fprofile-partial-training) pgo+=("$arg") ;;
        *) args+=("$arg") ;;
    esac
    [ "$previous" = -o ] && object=$arg
    previous=$arg
done
[ ${#pgo[@]} -gt 0 ] || exec ccache "$compiler" "${args[@]}"

object=${object#"$PWD"/}
gcda="$profile_dir/$(printf '%s' "${object%.*}" | tr / '#').gcda"
[ -f "$gcda" ] && export CCACHE_EXTRAFILES=$gcda

flags=$(printf ' %q' "$compiler" "${pgo[@]}")
key=$(printf '%s' "$flags" | sha256sum | cut -c1-16)
wrapper="$PWD/ccache-pgo/$key/$(basename "$compiler")"
if [ ! -x "$wrapper" ]; then
    mkdir -p "${wrapper%/*}"
    tmp=$(mktemp "${wrapper%/*}/.wrapper.XXXXXX")
    {
        printf '#!/bin/sh\n# %s\n' "$("$compiler" --version | head -1)"
        printf 'exec%s "$@"\n' "$flags"
    } > "$tmp"
    chmod +x "$tmp"
    mv -f "$tmp" "$wrapper"
fi
export CCACHE_COMPILERCHECK=content
exec ccache "$wrapper" "${args[@]}"
