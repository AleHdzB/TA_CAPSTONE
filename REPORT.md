# Week 11 — Day 2: Gateway Communication Failure

## Setup

Work was done inside the course container (`fd78da2f6655`) in `/workspace/TA_CAPSTONE` on branch `w11d2network`.

```bash
cd /workspace/TA_CAPSTONE
python3 -m venv .venv && . .venv/bin/activate
python -m pip install -r simulator/requirements.txt
cmake -S gateway -B gateway/build -DCMAKE_BUILD_TYPE=Debug
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure
python gateway/tools/init_database.py --db gateway/lab.sqlite
```

The parser test passed before any change:

```text
    Start 1: parser_complete
1/1 Test #1: parser_complete ..................   Passed    0.01 sec
100% tests passed, 0 tests failed out of 1
```

## Reproduction

The public check sends a network sign-on (0800) directly to the authorizer and then through the gateway:

```bash
python tests/test_public.py gateway/build/gateway
```

```text
PASS direct authorizer exchange
[gateway] Upstream response timed out or disconnected
ConnectionError: connection closed before the complete frame arrived
```

Manual reproduction used three terminals: authorizer on 8583, gateway on 8584 with `ISO8583_UPSTREAM_TIMEOUT_MS=30000`, and the client with `simulator/client-rules/network-sign-on.json`.

Direct request:

```text
[CLIENT RECEIVED LEG 2]
  "t": "0810",
  "39": "00",
[FLOW COMPLETE after leg 2]
```

Request through the gateway:

```text
[CLIENT SENT LEG 1]  wire length : 60 bytes
  "t": "0800"
[CLIENT TIMEOUT after 8.0s]
```

## Diagnostic evidence

Both TCP sessions were established, so the failure was above the transport layer:

```text
ESTAB 0 0 127.0.0.1:35592 127.0.0.1:8583 users:(("gateway",pid=227663,fd=13))
ESTAB 0 0 127.0.0.1:8584 127.0.0.1:58804 users:(("gateway",pid=227663,fd=7))
ESTAB 0 0 127.0.0.1:58804 127.0.0.1:8584 users:(("python",pid=227667,fd=3))
```

`strace` could not attach in this container (`ptrace` was denied), so thread states were read from `/proc`:

```text
ps -L -p 227693 -o pid,tid,stat,wchan:30
    PID     TID STAT WCHAN
 227693  227693 Sl   inet_csk_accept
 227693  227697 Sl   poll_schedule_timeout.constprop.0
```

GDB, launching the gateway under the debugger:

```gdb
break session.cpp:239
break session.cpp:227
break session.cpp:331
print message.size()   -> $1 = 62
print body.size()      -> $2 = 60
print n                -> $3 = 62
print payload.size()   -> $4 = 60
```

Backtrace at the third breakpoint:

```text
#0  payment_gateway::Session::start (...) at session.cpp:331
#1  payment_gateway::serve_client (...) at session.cpp:412
  1   ... "gateway"    accept ()
* 2   ... "gateway"    payment_gateway::Session::start at session.cpp:331
```

## Root cause

`prepare_upstream_frame()` removed the two-byte TCP length header from the incoming frame, but passed the size of the original frame (including those two bytes) to `encode_frame()`. The authorizer received a header declaring 62 payload bytes followed by only 60 bytes, waited for the missing two, and never replied. The gateway then timed out and closed the client connection. Direct requests were framed correctly by the client; locally declined transactions are never forwarded, so both kept working.

```cpp
std::string prepare_upstream_frame(const std::string& message) {
    const std::string_view body(message.data()+2,message.size()-2);
    return encode_frame(body,message.size());   // length 2 bytes too large
}
```

## Correction

```diff
-    return encode_frame(body,message.size());
+    return encode_frame(body,body.size());
```

Only `gateway/src/session.cpp` changed. The client, simulator and schema were not modified.

## Validation

With the normal timeout restored:

```text
python tests/test_public.py gateway/build/gateway
PASS direct authorizer exchange
PASS gateway-mediated exchange

ctest --test-dir gateway/build --output-on-failure
1/1 Test #1: parser_complete ..................   Passed    0.01 sec
```

Manual mediated sign-on and local decline regression:

```text
[CLIENT RECEIVED LEG 2]
  "t": "0810",
  "39": "00",
[FLOW COMPLETE after leg 2]

[CLIENT RECEIVED LEG 2]
  "t": "0110",
  "39": "14",
[FLOW COMPLETE after leg 2]

[gateway] forwarded MTI=0800 elapsed_ms=33
[gateway] local decline MTI=0100 code=14 elapsed_ms=19
```

No sensitive payment data is included; all messages are synthetic laboratory data.
