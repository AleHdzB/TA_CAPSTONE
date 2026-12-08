# Week 11 — Day 1: Debugging Fundamentals

## Contents

- `gateway/` — C++17 ISO 8583 gateway, CMake configuration, SQLite schema, and parser unit tests.
- `lecture/` — GDB lecture slides (PPTX).
- `worksheet/` — exercise instructions and five theory questions (PDF).
- `week11/day01/test_acceptance.py` — public integration tests.

## Prerequisites

Linux or the course development container with C++17, CMake, Boost headers, SQLite3 development files, Python 3 and GDB.

## Build

```bash
cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

## Public acceptance tests

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario normal
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

One of the acceptance scenarios is intentionally failing in the starting version. Do not modify the provided tests to force a passing result. Follow the worksheet instructions and submit the corrected source with `DEBUG_REPORT.md`.

## Debugging report — Week 11 Day 1

**Symptom.** A locally declined authorization (e.g. amount ≥ 1,000,000) returned the correct framed `0110` response with DE39 = `61`, but the SQLite transaction remained `PENDING` instead of becoming `DECLINED`/`61`.

**GDB evidence.** A breakpoint on `Session::record_transaction()` stopped twice for one request: first `msg.mti="0100"`, `direction="request"` (caller `gateway/src/session.cpp:302`, correct); then `msg.mti="0110"`, `msg.fields[39]="61"`, but `direction="request"` (caller `gateway/src/session.cpp:303`, wrong).

**Root cause and fix.** The locally generated response was recorded with the `"request"` direction label, so `record_transaction()` never matched it as a response and never ran its update branch. The one-word correction at `gateway/src/session.cpp:303` is:

```cpp
record_transaction(response,"response");
```

**Verification.** After rebuilding, the second GDB hit showed `direction="response"`; `ctest` passed (1/1) and both acceptance scenarios pass (`PASS local`, `PASS normal`). Full investigation, transcripts, and test results are in [`DEBUG_REPORT.md`](DEBUG_REPORT.md). Fix commit `952a1e86` on branch `w11d1debugging`.

No remote repository or cloud service is required to run this project.
