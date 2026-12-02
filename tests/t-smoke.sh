#!/bin/sh

set -eu

TEST_LIB_DIR=$(CDPATH='' cd -P "$(dirname "$0")" && pwd)
# shellcheck disable=SC1090,SC1091
. "$TEST_LIB_DIR/test-lib.sh"

test_lib_init

test_headless() {
   require_metrics
   htop_run -n 1
   assert_status 0
   assert_stdout_contains "PID"
}

test_tree() {
   require_metrics
   htop_run -n 5 -t
   assert_status 0
}

test_delay() {
   require_metrics
   htop_run -d 1 -n 5
   assert_status 0
}

test_long() {
   if [ "${HTOP_TEST_LONG:-0}" != 1 ]; then
      skip "HTOP_TEST_LONG is not set to 1"
   fi

   require_metrics
   htop_run -d 1 -n 50
   assert_status 0
}

run_test "runs headless for one iteration" test_headless
run_test "runs the tree view" test_tree
run_test "honours the delay option" test_delay
run_test "runs the long smoke test" test_long

test_lib_finish
