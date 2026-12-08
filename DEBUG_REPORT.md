# Week 11 — Day 1: Debugging Report

## Repository

```bash
git clone https://github.com/AleHdzB/TA_CAPSTONE.git
cd TA_CAPSTONE
git switch w11d1debugging
```

The `w11d1debugging` branch contains the corrected source and this report.
(`git checkout w11d1debugging` is an equivalent alternative to `git switch`.)

## 1. Initial observable symptom

The gateway built in Debug mode:

```bash
cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
```

and was launched with a listen address and an upstream authorizer address:

```bash
./build/gateway 0.0.0.0:8500 127.0.0.1:8600
```

A framed ISO 8583 `0100` request with amount `000001000000` (1,000,000) was sent to
`127.0.0.1:8500` using the `request()`/`framed()` helpers from
`week11/day01/test_acceptance.py`. The gateway correctly rejected the request under
its local validation rules and logged:

```text
[gateway] Listening on 0.0.0.0:8500
[gateway] local decline MTI=0100 code=61 elapsed_ms=0
```

The client received the correct framed `0110` decline response with DE39 = `61`.
However, the corresponding row in the SQLite `transactions` table remained in
status `PENDING` instead of transitioning to `DECLINED` with outcome code `61`.

This mismatch — **correct response on the wire, wrong state in the database** — was
reproducible with the manual client above and is exercised by the supplied
acceptance check:

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

Ordinary (forwarded) authorizations were handled correctly, which pointed the
investigation at how locally generated responses were recorded, rather than at
response composition or transport.

## 2. GDB investigation and observed evidence

The gateway was run under GDB (in the course container, where Boost headers are
available):

```bash
gdb --args ./build/gateway 0.0.0.0:8500 127.0.0.1:8600
```

```gdb
break main
break record_transaction
run
continue
```

> Setup note: an early attempt typed `set args 0.0.0.0:8500 127.0.0.1:8600 run`,
> which made GDB pass the word `run` as a third program argument (`argc=4`), so the
> gateway printed its usage message and exited with code 2. Removing the stray
> argument (or using `--args`) fixed the launch. This was a launch mistake, not the
> defect under investigation.

With `record_transaction` (`gateway/src/session.cpp:55`) breakpointed, the same
local-decline request stopped the function **twice**. Inspecting the arguments
(`info args`, or targeted `print msg.mti` / `print direction` /
`print msg.fields[39]`) and the caller (`bt`) gave:

| Stop | `msg.mti` | `direction` | `msg.fields[39]` | Caller | Interpretation |
|------|-----------|-------------|------------------|--------|----------------|
| 1st | `"0100"` | `"request"` | absent | `session.cpp:302` | correct |
| 2nd | `"0110"` | `"request"` | `"61"` | `session.cpp:303` | **inconsistent — the defect** |

`0110` is a *response* MTI (generated from `0100` by `make_decline`,
`session.cpp:268`), yet it was being recorded with direction `"request"`. A source
search confirmed all call sites:

```bash
grep -rn "record_transaction" gateway/src/
```

```text
gateway/src/session.cpp:302:  record_transaction(request,"request");
gateway/src/session.cpp:303:  record_transaction(response,"request");
gateway/src/session.cpp:318:  record_transaction(request,"request");
gateway/src/session.cpp:340:  record_transaction(response,"response");
```

Line 303 was the only call where a response message was labelled `"request"`;
the forwarded path at line 340 already used `"response"` correctly.

## 3. Root cause and correction

`Session::record_transaction()` (`session.cpp:55`) derives `is_request` from the
`direction` argument (`session.cpp:63`) and matches the MTI against the
request/response table (`session.cpp:57-62`: `0100`/`0110` → AUTHORIZATION,
`0200`/`0210` → FINANCIAL, etc.). In the local-decline block both calls used
`"request"`:

```cpp
record_transaction(request,"request");   // session.cpp:302 — correct
record_transaction(response,"request");  // session.cpp:303 — wrong label
```

Because the response was labelled `"request"`, its MTI `0110` matched no request
MTI, `operation` stayed null, and the function returned at `session.cpp:68`
without ever reaching the update branch (`session.cpp:99-115`) that sets
`status`/`outcome_code`. The decline was composed and sent correctly
(`session.cpp:298-307`), but the transaction row was never updated — hence
`PENDING` instead of `DECLINED`. (In the manual GDB session the function also
returns immediately at `session.cpp:56` when `ISO8583_DB_PATH` is unset, but the
argument mismatch at the breakpoint is visible regardless.)

The minimal correction changes only the direction label on line 303:

```diff
-                    record_transaction(response,"request");
+                    record_transaction(response,"response");
```

No protocol, schema, or test changes were made. Fix commit:
`952a1e86` ("Fix: record local decline responses with response direction"),
pushed to branch `w11d1debugging`.

## 4. Verification

After rebuilding, the GDB evidence reversed: the second breakpoint hit now showed
`msg.mti = "0110"` with `direction = "response"`, confirming the corrected pairing.

Final test results (run in the course container):

```bash
cmake --build build -j2
ctest --test-dir build --output-on-failure
# 1/1 Test #1: parser_complete ... Passed

python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
# PASS local: ISO responses, routing and persistence

python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario normal
# PASS normal: ISO responses, routing and persistence
```

Both scenarios pass: locally rejected transactions now end as
`DECLINED` with the correct DE39 outcome code in SQLite, are not forwarded
upstream, and forwarded authorizations continue to behave correctly.
