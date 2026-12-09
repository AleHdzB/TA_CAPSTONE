# W11D3 — Payment gateway starter project

This is the existing gateway baseline for the capstone, with the RB-01 card
expiration change implemented on `main`. The untouched starting point is kept
in the `baseline` tag. All acceptance tests are instructor-only; the unit and
end-to-end checks in this repository are the ones written for this assignment.

## Requirements

C++17, CMake, Boost headers, SQLite development headers and Python 3.

## Recreate and verify this assignment

### 1. Clone and inspect the Git history

```sh
git clone https://github.com/AleHdzB/TA_Project.git
cd TA_Project
git log --oneline --decorate -5     # feature commit at HEAD, baseline below it
git tag -n1 baseline                # unmodified canonical starter commit
```

### 2. Build the delivered feature and run all assignment tests

```sh
# On this workspace Boost headers are staged outside the repo. Skip this line
# on a machine where Boost is installed system-wide.
export CXXFLAGS="-I/tmp/opencode/boost-pkg/usr/include"

cmake -S . -B build-test -DBUILD_TESTING=ON
cmake --build build-test -j2
ctest --test-dir build-test --output-on-failure
./build-test/test_rb01_expiration
python3 tests/e2e_rb01_check.py
```

Expected results: `100% tests passed, 0 tests failed out of 1`; the test binary
prints `RB-01 tests: 36 checks, 0 failures`; the end-to-end script prints three
`PASS` lines and `E2E checks complete`.

### 3. Rebuild the original baseline (optional)

```sh
git worktree add /tmp/w11d3-baseline baseline
cmake -S /tmp/w11d3-baseline -B /tmp/w11d3-baseline/build -DBUILD_TESTING=OFF
cmake --build /tmp/w11d3-baseline/build -j2
```

With `BUILD_TESTING=OFF` the original CMake file builds only `gateway`,
`libiso8583_parser.a` and `libdatabase.a`; the instructor-only test target is
not built.

### 4. Run the gateway (optional)

```sh
python3 tools/init_database.py --db gateway.sqlite
ISO8583_DB_PATH="$PWD/gateway.sqlite" ./build-test/gateway 127.0.0.1:8500 127.0.0.1:8501
```

Start the classroom authorizer on the configured upstream address before
sending traffic. The gateway uses the existing two-byte length-prefixed ISO
8583 interface.

## Original build commands

```sh
cmake -S . -B build -DBUILD_TESTING=OFF
cmake --build build -j2
python3 tools/init_database.py --db gateway.sqlite
ISO8583_DB_PATH="$PWD/gateway.sqlite" ./build/gateway 127.0.0.1:8500 127.0.0.1:8501
```

Submit the completed worksheet with the repository clone URL. Keep the
implementation and runnable unit tests in your repository. Do not change the
database schema for Day 3.
