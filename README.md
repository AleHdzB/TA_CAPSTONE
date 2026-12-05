# Week 10 Day 5 — Payment Gateway Local Policy Enforcement

**GitHub repository:** <https://github.com/AleHdzB/TA_CAPSTONE>

---

## 1. Repository Setup & Branch Selection

Clone the repository and switch to the Day 5 branch:

```bash
git clone https://github.com/AleHdzB/TA_CAPSTONE.git
cd TA_CAPSTONE
git checkout w10d5codec
```

## 2. Building the Project & Running Tests

### Build

Configure and build the C++17 gateway with CMake:

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2
```

### Run the tests

Run the complete CTest suite, including parser, composer, database, TCP proxy,
and persistence integration tests:

```bash
ctest --test-dir build --output-on-failure
```

The public persistence tests can also be run directly:

```bash
python3 tests/public/test_persistence.py --gateway ./build/gateway
```

To run one persistence scenario, select a case:

```bash
python3 tests/public/test_persistence.py --gateway ./build/gateway --case authorized
python3 tests/public/test_persistence.py --gateway ./build/gateway --case declined
python3 tests/public/test_persistence.py --gateway ./build/gateway --case pending
python3 tests/public/test_persistence.py --gateway ./build/gateway --case network
python3 tests/public/test_persistence.py --gateway ./build/gateway --case reversal
python3 tests/public/test_persistence.py --gateway ./build/gateway --case parallel
```

## 3. Written Assignment Questions & Answers

### Question 1: Why can a gateway reject a request locally while an upstream authorization remains necessary for allowed requests?

A gateway can reject a request locally when it violates configured checks, such
as the amount limit, card-number checksum, or merchant authorization. Rejecting
such requests at ingress avoids sending known declines upstream. Passing local
checks means only that the request is eligible to be forwarded; it is not an
approval. The upstream authorizer makes the final decision using account and
issuer information that the gateway does not have.

### Question 2: Explain how backpressure differs from a transaction policy check.

Backpressure is a system-level resource-management mechanism. It limits or
pauses input when traffic arrives faster than the gateway can process it, to
protect memory and socket buffers. A transaction policy check evaluates the
contents of an ISO 8583 request against business rules. It is independent of
whether the system is currently under load.

### Question 3: Why should policy evaluation return an explicit result and reason instead of mixing database writes into every rule?

An explicit policy result keeps the decision and response code visible and
consistent, and makes the decision path easier to test and maintain. Separating
database writes from individual rules avoids duplicate or partially applied
updates and gives persistence a single, controlled point in the request flow.
The merchant check may read from the database, but transaction persistence is
handled separately from the policy decision.

### Question 4: What is the risk of treating an SQL lookup failure as “merchant not registered”?

An SQL lookup failure means the gateway could not complete the check; it does
not mean the merchant is absent. Treating a technical failure as an ordinary
merchant decline can mask a database outage and incorrectly decline requests.
The gateway should distinguish a successful lookup with no matching merchant
from a database error and handle the latter as a technical failure.

### Question 5: Why is a monotonic clock preferable to wall-clock time when measuring gateway latency?

A monotonic clock, such as C++ `std::chrono::steady_clock`, advances steadily
and is not affected by changes to the system clock. Wall-clock time can shift
because of synchronization or manual adjustment, which can make elapsed-time
measurements inaccurate or even negative.
