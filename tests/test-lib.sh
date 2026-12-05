#!/bin/sh
#
# Shared helpers for the htop shell test suite.
#
# This file is sourced by tests/t-*.sh; it is not executable on its own.

test_lib_init() {
   TEST_SCRIPT_DIR=$(CDPATH='' cd -P "$(dirname "$0")" && pwd)
   : "${HTOP:=$TEST_SCRIPT_DIR/../htop}"

   case $HTOP in
      /*) ;;
      *)
         _htop_dir=$(CDPATH='' cd -P "$(dirname "$HTOP")" && pwd)
         HTOP="$_htop_dir/$(basename "$HTOP")"
         ;;
   esac

   if [ ! -x "$HTOP" ]; then
      printf 'error: htop binary not found or not executable: %s\n' "$HTOP" >&2
      exit 1
   fi

   TEST_TMPDIR=$(mktemp -d "${TMPDIR:-/tmp}/htop-test.XXXXXX") || {
      printf 'error: cannot create a temporary directory\n' >&2
      exit 1
   }
   trap 'test_lib_cleanup' 0
   trap 'exit 1' 1 2 15

   if [ -n "${HTOP_TEST_CONFIG:-}" ] && [ ! -r "$HTOP_TEST_CONFIG" ]; then
      printf 'error: HTOP_TEST_CONFIG is not readable: %s\n' "$HTOP_TEST_CONFIG" >&2
      exit 1
   fi

   TEST_HOME=$TEST_TMPDIR/home
   TEST_STDOUT=$TEST_TMPDIR/stdout
   TEST_STDERR=$TEST_TMPDIR/stderr
   mkdir -p "$TEST_HOME"

   TEST_PROG=$(basename "$HTOP")
   TEST_METRICS_OK=1
   TEST_METRICS_REASON=

   if [ "$TEST_PROG" = pcp-htop ]; then
      _probe_err=$TEST_TMPDIR/probe-stderr
      if ! env HOME="$TEST_HOME" \
               XDG_CONFIG_HOME="$TEST_HOME/.config" \
               HTOPRC="$TEST_HOME/probe-htoprc" \
               TERM=xterm \
               LC_ALL=C \
               "$HTOP" -n 1 >/dev/null 2>"$_probe_err"; then
         if grep -q -e 'PCP metric source' -e 'cannot lookup metric names' "$_probe_err"; then
            TEST_METRICS_OK=0
            TEST_METRICS_REASON=$(head -n 1 "$_probe_err")
         fi
      fi
   fi

   TEST_PASS=0
   TEST_FAIL=0
   TEST_SKIP=0
   TEST_STATUS=0
   TEST_CMD=
   HTOP_RUN_ENV=
}

test_lib_cleanup() {
   [ -n "${TEST_TMPDIR:-}" ] || return 0

   if [ "${HTOP_TEST_KEEP:-0}" = 1 ] && [ "${TEST_FAIL:-0}" -ne 0 ]; then
      printf 'test artefacts kept in %s\n' "$TEST_TMPDIR" >&2
   else
      rm -rf "$TEST_TMPDIR"
   fi
}

test_lib_finish() {
   _total=$((TEST_PASS + TEST_FAIL + TEST_SKIP))
   printf '\n%d tests: %d passed, %d failed, %d skipped\n' \
      "$_total" "$TEST_PASS" "$TEST_FAIL" "$TEST_SKIP"

   if [ "$TEST_FAIL" -ne 0 ]; then
      exit 1
   fi
   exit 0
}

run_test() {
   _desc=$1
   _fn=$2

   HTOP_RUN_ENV=
   TEST_STATUS=0
   TEST_CMD=
   : >"$TEST_STDOUT"
   : >"$TEST_STDERR"

   if ( "$_fn" ); then
      _rc=0
   else
      _rc=$?
   fi

   case $_rc in
      0)
         TEST_PASS=$((TEST_PASS + 1))
         printf 'ok %d - %s\n' "$((TEST_PASS + TEST_FAIL + TEST_SKIP))" "$_desc"
         ;;
      77)
         TEST_SKIP=$((TEST_SKIP + 1))
         printf 'ok %d - %s # SKIP\n' "$((TEST_PASS + TEST_FAIL + TEST_SKIP))" "$_desc"
         ;;
      *)
         TEST_FAIL=$((TEST_FAIL + 1))
         printf 'not ok %d - %s\n' "$((TEST_PASS + TEST_FAIL + TEST_SKIP))" "$_desc"
         ;;
   esac
}

htop_run() {
   TEST_STATUS=0
   TEST_CMD=$*

   : >"$TEST_HOME/htoprc"
   if [ -n "${HTOP_TEST_CONFIG:-}" ]; then
      cp "$HTOP_TEST_CONFIG" "$TEST_HOME/htoprc"
   fi

# shellcheck disable=SC2086  # HTOP_RUN_ENV is a list of VAR=VALUE assignments
   env HOME="$TEST_HOME" \
       XDG_CONFIG_HOME="$TEST_HOME/.config" \
       HTOPRC="$TEST_HOME/htoprc" \
       TERM="${HTOP_TEST_TERM:-xterm}" \
       LC_ALL=C \
       $HTOP_RUN_ENV \
       "$HTOP" "$@" >"$TEST_STDOUT" 2>"$TEST_STDERR" || TEST_STATUS=$?
}

_diag() {
   printf '  %s\n' "$*" >&2
   printf '  command: %s\n' "${TEST_CMD:-<none>}" >&2

   if [ -s "$TEST_STDERR" ]; then
      printf '  stderr:\n' >&2
      sed 's/^/    /' "$TEST_STDERR" >&2
   fi

   if [ -s "$TEST_STDOUT" ]; then
      printf '  stdout:\n' >&2
      sed -n '1,20p' "$TEST_STDOUT" | sed 's/^/    /' >&2
   fi
}

assert_status() {
   _expected=$1
   if [ "$TEST_STATUS" -ne "$_expected" ]; then
      _diag "expected exit status $_expected, got $TEST_STATUS"
      exit 1
   fi
}

assert_stdout_contains() {
   if ! grep -F -e "$1" "$TEST_STDOUT" >/dev/null 2>&1; then
      _diag "stdout does not contain: $1"
      exit 1
   fi
}

assert_stderr_contains() {
   if ! grep -F -e "$1" "$TEST_STDERR" >/dev/null 2>&1; then
      _diag "stderr does not contain: $1"
      exit 1
   fi
}

skip() {
   printf '  skip: %s\n' "$*" >&2
   exit 77
}

require_metrics() {
   if [ "$TEST_METRICS_OK" != 1 ]; then
      skip "$TEST_PROG cannot access PCP metrics: ${TEST_METRICS_REASON:-unknown error}"
   fi
}
