#!/bin/sh

set -eu

TEST_LIB_DIR=$(CDPATH='' cd -P "$(dirname "$0")" && pwd)
# shellcheck disable=SC1090,SC1091
. "$TEST_LIB_DIR/test-lib.sh"

test_lib_init

test_readonly() {
   require_metrics
   htop_run --readonly -n 1
   assert_status 0
}

test_no_meters() {
   require_metrics
   htop_run --no-meters -n 1
   assert_status 0
}

test_no_color_env() {
   require_metrics
   # shellcheck disable=SC2034  # read by htop_run
   HTOP_RUN_ENV=NO_COLOR=1
   htop_run -n 1
   assert_status 0
}

test_unwritable_htoprc() {
   require_metrics
   # shellcheck disable=SC2034  # read by htop_run
   HTOP_RUN_ENV=HTOPRC=/nonexistent/htoprc
   htop_run -n 1
   assert_status 0
   assert_stderr_contains "/nonexistent/htoprc"
}

run_test "runs with --readonly" test_readonly
run_test "runs with --no-meters" test_no_meters
run_test "honours NO_COLOR" test_no_color_env
run_test "warns about an unwritable HTOPRC" test_unwritable_htoprc

test_lib_finish
