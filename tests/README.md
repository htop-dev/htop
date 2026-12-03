# htop shell test suite

This directory contains the small, POSIX `sh` test suite for htop. It covers
the command-line contract and headless run smoke tests. It does not drive the
interactive UI.

## Running

After building htop:

    make check

The suite tests whichever binary the build produced (`htop`, or `pcp-htop`
for `--enable-pcp` builds).

Or run the suite directly:

    ./tests/run-tests.sh

To test a different binary:

    HTOP=/path/to/htop ./tests/run-tests.sh

## Environment

| Variable | Meaning |
|---|---|
| `HTOP` | Binary to test. Defaults to `../htop` relative to this directory. |
| `HTOP_TEST_LONG` | Set to `1` to include the longer `-d 1 -n 50` smoke run. |
| `HTOP_TEST_CONFIG` | Optional htoprc copied into the temporary `HTOPRC` for each run. It must be readable; an unreadable path is an error. |
| `HTOP_TEST_TERM` | `TERM` value for test runs. Defaults to `xterm`. |
| `HTOP_TEST_KEEP` | Set to `1` to keep the temp directory when a test fails. |

Each run gets its own temporary `HOME`, `XDG_CONFIG_HOME`, and `HTOPRC`, so the
user's real configuration is never read or written.

## Coverage

- `t-cli.sh`: `--version`, `--help`, `--sort-key=help`, invalid options,
  missing option arguments, invalid iteration counts.
- `t-smoke.sh`: headless `-n`, tree view, delay option, optional long run.
- `t-config.sh`: `--readonly`, `--no-meters`, `NO_COLOR`, unwritable `HTOPRC`.

Tests assert on exit codes and stable strings only; they do not parse escape
sequences or volatile process data.

`pcp-htop` runs the same tests. Its runtime tests need a PCP metric source
(a running `pmcd` or the locally installed PMDAs); when neither is available
they are reported as skipped with the reason, while the command-line tests
still run.

## Why not in the GitHub Actions workflow?

Inline `run:` steps are fine for installing packages and building. Test logic
does not belong there: it cannot be run by contributors locally, has no
assertions or isolation, is duplicated across jobs, and is invisible to
`make check` and `make distcheck`. Keeping the suite in `tests/` and invoking
it from CI keeps the workflow small and the tests reproducible.

## Adding a test

Add a `t-*.sh` file that sources `test-lib.sh`, defines test functions, and
calls `run_test` for each one. See the existing files for the pattern. The
runner discovers `t-*.sh` automatically, and `EXTRA_DIST` distributes every
`tests/*.sh`, so no build-system change is needed for a new test file.

## Legacy

`test_spec.lua` and the Travis configuration were removed because they could
not run against the current tree. `TESTPLAN` remains as a manual QA checklist.
