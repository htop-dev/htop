#!/bin/sh

set -eu

TEST_LIB_DIR=$(CDPATH='' cd -P "$(dirname "$0")" && pwd)
# shellcheck disable=SC1090,SC1091
. "$TEST_LIB_DIR/test-lib.sh"

test_lib_init

test_version() {
   htop_run --version
   assert_status 0
   assert_stdout_contains "$TEST_PROG "
}

test_help() {
   htop_run --help
   assert_status 0
   assert_stdout_contains "--max-iterations"
}

test_sort_key_help() {
   htop_run --sort-key=help
   assert_status 0
   assert_stdout_contains "PID"
   assert_stdout_contains "Command"
}

test_invalid_option() {
   htop_run --definitely-not-an-option
   assert_status 1
   assert_stderr_contains "unrecognized option"
}

test_missing_argument() {
   htop_run -d
   assert_status 1
   assert_stderr_contains "option requires an argument"
}

test_bad_iteration_count() {
   htop_run -n 0
   assert_status 1
   assert_stderr_contains "must be positive"
}

run_test "--version reports the htop version" test_version
run_test "--help lists the supported options" test_help
run_test "--sort-key=help lists columns" test_sort_key_help
run_test "rejects an invalid option" test_invalid_option
run_test "rejects a missing option argument" test_missing_argument
run_test "rejects a non-positive iteration count" test_bad_iteration_count

test_lib_finish
