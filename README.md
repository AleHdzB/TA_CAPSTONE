# Week 11 — Day 2: Network Troubleshooting

**Repository:** https://github.com/AleHdzB/TA_CAPSTONE/tree/w11d2network

## Replication: clone the repository and select the branch

```bash
git clone https://github.com/AleHdzB/TA_CAPSTONE.git
cd TA_CAPSTONE
git switch w11d2network
```

The `w11d2network` branch contains the supplied Day 2 project, the corrected gateway source and `REPORT.md`. Use Linux or WSL2, synthetic lab data only, and a debug build so GDB can step through the source.

## Assignment

Download `W11D2_Assignment_YourName.docx` and the project ZIP `W11D2_Gateway_Project.zip`. Read the `README.md` inside the ZIP for the setup and run commands. Write the Part I answers in the document, rename it with your name, and submit it together with the corrected project archive.

**Total: 100 points.** Answer all five questions and complete the practical task.

### Part I: Theoretical questions (50 points)

1. **TCP connections (10 points).** A client successfully establishes a TCP connection to a remote server but never receives a response to its request. Does the successful connection prove that the remote application is functioning correctly? Explain your answer and identify three possible causes of this behavior.

2. **Socket inspection (10 points).** Consider the simplified output from `ss -tnp` below. Explain what `ESTAB`, `Recv-Q` and `Send-Q` represent. What might explain the presence of 4096 bytes in the receive queue?

   ```text
   State  Recv-Q  Send-Q  Local Address     Peer Address
   ESTAB  4096    0       127.0.0.1:5000    127.0.0.1:42130
   ```

3. **System call tracing (10 points).** A process appears to be unresponsive. Running `strace` reveals that one of its threads remains blocked inside a `poll()` system call. What does this observation tell you about the thread's execution? Is it sufficient evidence to conclude that the application contains a defect? Justify your answer.

4. **Encrypted communication (10 points).** Two payment systems communicate over TLS. A TCP connection is successfully established, but the TLS handshake fails. Explain why a successful TCP connection does not guarantee successful TLS communication. Identify three possible causes of a TLS handshake failure and describe how you would investigate them.

5. **Investigation methodology (10 points).** A distributed application consists of three independent services. Users report intermittent transaction failures, but all three processes remain running. Describe a systematic investigation strategy to isolate the failing component. Explain how you would use application logs, timestamps, socket inspection and controlled experiments to support your conclusions.

### Part II: Incident report — Gateway communication failure (50 points)

A regression has been reported in the payment gateway. Requests sent directly to the authorizer are processed successfully. When the same valid requests are routed through the gateway, the client does not receive the expected response.

**Reported observations.** All processes are running; TCP connections are established; direct communication works; requests requiring authorizer communication fail through the gateway; locally rejected transactions still receive a response; the gateway remains operational after the failure.

**Requirements.**

- Build and execute the supplied gateway project.
- Reproduce the failure using the course simulator. Compare direct and gateway-mediated requests.
- Investigate using the diagnostic tools presented in the lecture and collect evidence.
- Identify and explain the root cause.
- Correct the defect without modifying the client or authorizer.
- Verify successful forwarding and check that existing functionality has not regressed.

**Deliverables.** Submit an archive containing the corrected C++17 gateway and a `REPORT.md` with reproduction steps, diagnostic commands and relevant output, interpretation of evidence, root cause, correction and validation results. Do not include sensitive payment data in the report.

For interactive inspection, you may set `ISO8583_UPSTREAM_TIMEOUT_MS=30000`. Restore the normal timeout for final validation. Increasing the timeout is not a correction.

| Practical assessment | Points |
|---|---:|
| Failure reproduction | 5 |
| Diagnostic evidence | 10 |
| Root cause analysis | 10 |
| Correct implementation | 15 |
| Regression validation | 10 |
| **Total practical** | **50** |

| Assignment total | Points |
|---|---:|
| Part I: Theory (five questions) | 50 |
| Part II: Practical task | 50 |
| **Total** | **100** |

## Setup

Install CMake, a C++17 compiler, Boost headers, SQLite development headers, Python 3, GDB, `strace` and `iproute2`. From the project root, prepare the environment:

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r simulator/requirements.txt
cmake -S gateway -B gateway/build -DCMAKE_BUILD_TYPE=Debug
cmake --build gateway/build -j2
ctest --test-dir gateway/build --output-on-failure
python gateway/tools/init_database.py --db gateway/lab.sqlite
```

## Run the simulator and gateway

Terminal 1 — authorizer, from the project root with the virtual environment active:

```sh
python simulator/server.py --host 127.0.0.1 --port 8583 --spec simulator/specs/nibss-v1.16.json --rules simulator/rules/nibss-rules.json --framing binary-2 --timeout 300
```

Terminal 2 — gateway:

```sh
ISO8583_DB_PATH="$PWD/gateway/lab.sqlite" ISO8583_UPSTREAM_TIMEOUT_MS=30000 gateway/build/gateway 127.0.0.1:8584 127.0.0.1:8583
```

Terminal 3 — client, with the virtual environment active:

```sh
python simulator/client.py --host 127.0.0.1 --port 8583 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
python simulator/client.py --host 127.0.0.1 --port 8584 --spec simulator/specs/nibss-v1.16.json --rules simulator/client-rules/network-sign-on.json --framing binary-2 --timeout 40
```

The first command provides the direct baseline. Use the second to reproduce the incident. For final validation, restore the normal upstream timeout by omitting the override. Do not change the simulator to repair the gateway.

Public checks: `python tests/test_public.py gateway/build/gateway` runs the direct and gateway-mediated network management paths against the supplied simulator. The mediated check is expected to fail before repair. Parser tests are independent of the incident.

## Correction and validation

The defect was in `gateway/src/session.cpp`: `prepare_upstream_frame()` removed the two-byte TCP header but passed the length of the original frame to `encode_frame()`, so the authorizer waited for two bytes that never arrived. The fix uses the payload length:

```diff
-    return encode_frame(body,message.size());
+    return encode_frame(body,body.size());
```

After rebuilding with the normal timeout, both public checks pass (`PASS direct authorizer exchange`, `PASS gateway-mediated exchange`), `ctest` passes 1/1, and locally declined transactions still receive their own response. Full reproduction steps, GDB/`ss`/`strace` evidence, interpretation and outputs are in [`REPORT.md`](REPORT.md). Submit the corrected archive together with the renamed assignment document.
