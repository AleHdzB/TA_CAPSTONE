# Week 11 — Day 2: Network Troubleshooting

**Repository:** https://github.com/AleHdzB/TA_CAPSTONE/tree/w11d2network

## Replication: clone the repository and select the branch

```bash
git clone https://github.com/AleHdzB/TA_CAPSTONE.git
cd TA_CAPSTONE
git switch w11d2network
```

All commands below were run inside the course container in `/workspace/TA_CAPSTONE`. Only synthetic laboratory messages are used; no real payment data appears in this report.

The base container does not include the diagnostic tools used later, so install `iproute2` (for `ss`) and `strace` as part of replication:

```bash
apt-get update
apt-get install -y strace iproute2
```

Inside this container the commands run as root; on a normal Linux system, prefix them with `sudo`.

## Environment and build

```bash
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r simulator/requirements.txt
cmake -S gateway -B gateway/build -DCMAKE_BUILD_TYPE=Debug
cmake --build gateway/build -j2
python gateway/tools/init_database.py --db gateway/lab.sqlite
```

The parser test was healthy before any change, so the fault was not in ISO 8583 decoding:

```text
ctest --test-dir gateway/build --output-on-failure
    Start 1: parser_complete
1/1 Test #1: parser_complete ..................   Passed    0.01 sec
100% tests passed, 0 tests failed out of 1
```

## Reproduction steps

Three terminals are needed: authorizer on 8583, gateway on 8584, and a client.

**Terminal 1 — authorizer:**

```bash
python simulator/server.py --host 127.0.0.1 --port 8583 \
  --spec simulator/specs/nibss-v1.16.json --rules simulator/rules/nibss-rules.json \
  --framing binary-2 --timeout 300
```

**Terminal 2 — gateway, with the longer timeout used only for inspection:**

```bash
ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" ISO8583_UPSTREAM_TIMEOUT_MS=30000 \
  gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```

**Terminal 3 — direct baseline, then the same request through the gateway:**

```bash
python simulator/client.py --host 127.0.0.1 --port 8583 \
  --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json \
  --framing binary-2 --timeout 10
python simulator/client.py --host 127.0.0.1 --port 8584 \
  --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json \
  --framing binary-2 --timeout 8
```

Direct request result:

```text
[CLIENT RECEIVED LEG 2]
  "t": "0810",
  "39": "00",
[FLOW COMPLETE after leg 2]
```

Gateway-mediated request result:

```text
[CLIENT SENT LEG 1]  wire length : 60 bytes
  "t": "0800"
[CLIENT TIMEOUT after 8.0s]
```

The same difference appears in the supplied public check, which sends a network sign-on directly and then through the gateway:

```bash
python tests/test_public.py gateway/build/gateway
```

```text
PASS direct authorizer exchange
[gateway] Upstream response timed out or disconnected
ConnectionError: connection closed before the complete frame arrived
```

Increasing `ISO8583_UPSTREAM_TIMEOUT_MS` only made the client wait longer; it did not change the outcome. It was reset to the default for final validation.

## Diagnostic commands and relevant output

### Socket inspection

While the mediated request was pending, both TCP sessions were established:

```text
$ ss -tnp | grep -E "8583|8584"
ESTAB      0      0          127.0.0.1:49928    127.0.0.1:8583  users:(("gateway",pid=227388,fd=13))
ESTAB      0      0          127.0.0.1:8583     127.0.0.1:49928 users:(("python",pid=227378,fd=4))
```

### Thread state

`strace` could not attach in this container because `ptrace` was denied, so I read the thread states from `/proc`:

```text
$ ps -L -p 227693 -o pid,tid,stat,wchan:30
    PID     TID STAT WCHAN
 227693  227693 Sl   inet_csk_accept
 227693  227697 Sl   poll_schedule_timeout.constprop.0
```

The main accept loop was idle and the worker handling this client was sleeping in `poll()`, waiting for a reply that never arrived.

### GDB

I launched the gateway under GDB and set breakpoints on the frame-building helper and the upstream read:

```gdb
gdb --args gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
break session.cpp:239
break session.cpp:227
break session.cpp:331
run
```

While the client waited, the debugger stopped on these lines:

```text
Thread 2 "gateway" hit Breakpoint 1, ...::prepare_upstream_frame (...) at session.cpp:239
239	    return encode_frame(body,message.size());

$1 = 62        # message.size()
$2 = 60        # body.size()

Thread 2 "gateway" hit Breakpoint 2, ...::encode_frame (payload=..., n=62) at session.cpp:227

$3 = 62        # n
$4 = 60        # payload.size()

Thread 2 "gateway" hit Breakpoint 3, ...::Session::start (...) at session.cpp:331

#0  payment_gateway::Session::start (...) at session.cpp:331
#1  payment_gateway::serve_client (...) at session.cpp:412
```

## Interpretation of evidence

The established sockets rule out a connection failure. The worker blocked in `poll()` shows the gateway is waiting for an authorizer response, and the backtrace places that wait at the upstream `read_frame()` call. The decisive detail is in the GDB values: the full client frame is 62 bytes, but the payload after removing the two-byte TCP header is 60 bytes. `encode_frame()` is nevertheless called with a declared length of 62. The authorizer therefore waits for two bytes that are never sent, so it cannot compose a response. Direct requests work because the client frames them correctly; locally declined transactions work because they are never forwarded.

## Root cause

`prepare_upstream_frame()` in `gateway/src/session.cpp` stripped the two-byte length header from the incoming frame, then passed `message.size()` — the size of the **original** frame, including those two bytes — to `encode_frame()`:

```cpp
std::string prepare_upstream_frame(const std::string& message) {
    const std::string_view body(message.data()+2,message.size()-2);
    return encode_frame(body,message.size());   // length 2 bytes too large
}
```

The header announced 62 payload bytes while only 60 were written. This is a framing defect in the gateway, not a network, simulator or client problem.

## Correction

The only change is to pass the length of the payload actually being framed:

```diff
-    return encode_frame(body,message.size());
+    return encode_frame(body,body.size());
```

No client, simulator, schema or timeout constant was modified.

## Validation results

With the normal timeout restored:

```text
$ python tests/test_public.py gateway/build/gateway
PASS direct authorizer exchange
[gateway] forwarded MTI=0800 elapsed_ms=2
PASS gateway-mediated exchange

$ ctest --test-dir gateway/build --output-on-failure
1/1 Test #1: parser_complete ..................   Passed    0.01 sec
100% tests passed, 0 tests failed out of 1
```

Manual mediated sign-on and a locally declined authorization both complete:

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

Both original behaviours are preserved: forwarded authorizations receive a response, and locally rejected transactions still decline on their own. All message values shown are synthetic course lab data.
