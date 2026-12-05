#!/bin/sh

set -eu

TEST_DIR=$(CDPATH='' cd -P "$(dirname "$0")" && pwd)
: "${HTOP:=$TEST_DIR/../htop}"
export HTOP

total=0
failed=0

for test_script in "$TEST_DIR"/t-*.sh; do
   [ -e "$test_script" ] || continue
   total=$((total + 1))
   printf '\n== %s ==\n' "$(basename "$test_script")"
   if sh "$test_script"; then
      :
   else
      failed=$((failed + 1))
   fi
done

if [ "$total" -eq 0 ]; then
   printf 'error: no test scripts found in %s\n' "$TEST_DIR" >&2
   exit 1
fi

printf '\n%d test scripts, %d failed\n' "$total" "$failed"

[ "$failed" -eq 0 ]
