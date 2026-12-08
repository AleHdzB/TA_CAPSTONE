# Week 11 — Day 1: Debugging Report

## Repository

```bash
git clone https://github.com/AleHdzB/TA_CAPSTONE.git
cd TA_CAPSTONE
git switch w11d1debugging
```

## Initial Observable Symptom

The project is a C++ payment gateway application built with CMake.

The gateway was built in Debug mode:

```bash
cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
```

It was launched with:

```bash
./build/gateway 0.0.0.0:8500 127.0.0.1:8600
```

The gateway logged a local decline:

```text
[gateway] Listening on 0.0.0.0:8500
[gateway] local decline MTI=0100 code=61 elapsed_ms=0
```

The investigation focused on transaction recording in `Session::record_transaction()`.

## GDB Commands and Observed Evidence

The application was compiled in Debug mode and executed with GDB:

```bash
gdb ./build/gateway
```

```gdb
set args 0.0.0.0:8500 127.0.0.1:8600
break main
break record_transaction
run
continue
info args
finish
step
```

GDB stopped at `main()`:

```text
Breakpoint 1, main (argc=3, argv=...)
at /root/gateway/src/main.cpp:24
```

The first call to `record_transaction()` contained:

```text
msg.mti = "0100"
direction = "request"
```

The second call contained:

```text
msg.mti = "0110"
direction = "request"
```

MTI `0110` is a response, but the function received the `"request"` direction.

Source search:

```bash
grep -rn "record_transaction" gateway/src/
```

```text
gateway/src/session.cpp:302: record_transaction(request,"request");
gateway/src/session.cpp:303: record_transaction(response,"request");
gateway/src/session.cpp:318: record_transaction(request,"request");
gateway/src/session.cpp:340: record_transaction(response,"response");
```

## Root Cause and Correction

The response message in `gateway/src/session.cpp` was recorded with the wrong direction at line 303.

Original code:

```cpp
record_transaction(response, "request");
```

Corrected code:

```cpp
record_transaction(response, "response");
```

This correction ensures that MTI `0110` is classified as a response and updates the matching transaction with status `DECLINED` and outcome code `61`.

## Final Test Results

### Build

Command:

```bash
cmake --build build -j2
```

Result:

```text
[100%] Linking CXX executable gateway
[100%] Built target gateway
```

Exit code: `0`

### CTest

Command:

```bash
ctest --test-dir build --output-on-failure
```

Result:

```text
1/1 Test #1: parser_complete ... Passed

100% tests passed, 0 tests failed out of 1
```

Exit code: `0`

### Acceptance Tests

Normal scenario:

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario normal
```

```text
PASS normal: ISO responses, routing and persistence
```

Exit code: `0`

Local scenario:

```bash
python3 week11/day01/test_acceptance.py build/gateway gateway/schema.sql --scenario local
```

```text
PASS local: ISO responses, routing and persistence
```

Exit code: `0`

## Complete Log

```text
root@72f36ff0fb8f:~# cmake -S gateway -B build -DCMAKE_BUILD_TYPE=Debug
-- The CXX compiler identification is GNU 12.2.0
-- Detecting CXX compiler ABI info
-- Detecting CXX compiler ABI info - done
-- Check for working CXX compiler: /usr/bin/c++ - skipped
-- Detecting CXX compile features
-- Detecting CXX compile features - done
-- Performing Test CMAKE_HAVE_LIBC_PTHREAD
-- Performing Test CMAKE_HAVE_LIBC_PTHREAD - Success
-- Found Threads: TRUE
-- Found SQLite3: /usr/include (found version 3.40.1)
-- Configuring done
-- Generating done
-- Build files have been written to: /root/build

root@72f36ff0fb8f:~# cmake --build build -j2
[  9%] Building CXX object CMakeFiles/iso8583_parser.dir/src/iso8583_parser.cpp.o
[ 18%] Building CXX object CMakeFiles/database.dir/src/database.cpp.o
[ 27%] Linking CXX static library libdatabase.a
[ 36%] Linking CXX static library libiso8583_parser.a
[ 36%] Built target iso8583_parser
[ 36%] Built target database
[ 45%] Building CXX object CMakeFiles/test_parser.dir/tests/test_parser.cpp.o
[ 54%] Linking CXX executable test_parser
[ 63%] Built target test_parser
[ 72%] Building CXX object CMakeFiles/gateway.dir/src/main.cpp.o
[ 81%] Building CXX object CMakeFiles/gateway.dir/src/session.cpp.o
[ 90%] Building CXX object CMakeFiles/gateway.dir/src/logger.cpp.o
[100%] Linking CXX executable gateway
[100%] Built target gateway

root@72f36ff0fb8f:~# ctest --test-dir build --output-on-failure
Internal ctest changing into directory: /root/build
Test project /root/build
    Start 1: parser_complete
1/1 Test #1: parser_complete ..................   Passed    0.02 sec

100% tests passed, 0 tests failed out of 1

Total Test time (real) =   0.05 sec

root@72f36ff0fb8f:~# gdb ./build/gateway
(gdb) set args 0.0.0.0:8500 127.0.0.1:8600
(gdb) break main
Breakpoint 1 at 0x61cca39722e5: file /root/gateway/src/main.cpp, line 24.
(gdb) break record_transaction
Breakpoint 2 at 0x61cca3986feb: file /root/gateway/src/session.cpp, line 56.
(gdb) run
Starting program: /root/build/gateway 0.0.0.0:8500 127.0.0.1:8600

Breakpoint 1, main (argc=3, argv=0x7fff5ca31ef8) at /root/gateway/src/main.cpp:24
24          if(argc!=3) { std::cerr << "Usage: gateway LISTEN_IPV4:PORT AUTHORIZER_IPV4:PORT\n"; return 2; }
(gdb) continue
Continuing.
[gateway] Listening on 0.0.0.0:8500

Thread 2 "gateway" hit Breakpoint 2, payment_gateway::Session::record_transaction
msg.mti = "0100"
direction = "request"

(gdb) finish
payment_gateway::Session::start
303                         record_transaction(response,"request");

(gdb) step
Thread 2 "gateway" hit Breakpoint 2, payment_gateway::Session::record_transaction
msg.mti = "0110"
direction = "request"

(gdb) shell grep -rn "record_transaction" gateway/src/
gateway/src/session.cpp:55:void Session::record_transaction(const ParsedMessage& msg, const char* direction) {
gateway/src/session.cpp:302: record_transaction(request,"request");
gateway/src/session.cpp:303: record_transaction(response,"request");
gateway/src/session.cpp:318: record_transaction(request,"request");
gateway/src/session.cpp:340: record_transaction(response,"response");
```

## Conclusion

The final build completed successfully, all CTest tests passed, and both supplied acceptance scenarios passed.

The correction ensures that response messages are recorded with the `"response"` direction label instead of `"request"`.
