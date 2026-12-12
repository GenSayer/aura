#!/bin/sh
# Generate Domato pages and run them through the document view with
# script on, or skip (exit 77) when Domato has not been fetched.
#
# Usage: tests/domato/run-domato.sh RUNNER BUILD_DIR COUNT SEED SECONDS
#
#   RUNNER     the fuzz_domato program (build/asan/tests/js/fuzz_domato)
#   BUILD_DIR  the folder holding domato/ (build/ in the checkout); the
#              pages go to BUILD_DIR/domato-out/SEED
#   COUNT      pages to generate
#   SEED       seed for the generator and the runner
#   SECONDS    wall-clock cap for the runner
#
# To fetch Domato, run tests/domato/fetch-domato.sh. A page that fails is
# named in the runner's output; run it again alone with
#   RUNNER replay BUILD_DIR/domato-out/SEED/fuzz-N.html
runner=$1
build=$2
count=$3
seed=$4
secs=$5
here=$(cd "$(dirname "$0")" && pwd)
if [ ! -f "$build/domato/generator.py" ]; then
    echo "run-domato: no $build/domato (run tests/domato/fetch-domato.sh); skipped"
    exit 77
fi
out=$build/domato-out/$seed
rm -rf "$out"
# From inside BUILD_DIR, with relative paths: on Windows the build passes
# C:/..., which an MSYS2 Python takes for a relative path. A native Python
# there may be called only "python".
py=python3
"$py" -c "" >/dev/null 2>&1 || py=python
(cd "$build" && "$py" -I "$here/generate.py" domato "domato-out/$seed" "$count" "$seed") >/dev/null || {
    echo "run-domato: the generator failed" >&2
    exit 1
}
exec "$runner" "$secs" "$seed" "$out"/*.html
