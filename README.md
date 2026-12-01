# C++ TCP Payment Gateway Proxy

## Overview

A multi-threaded C++17 TCP gateway proxy designed to transparently relay binary data streams between client applications and an upstream ISO 8583 payment authorizer.

## Build and Execution Instructions

### Compilation

```sh
make
```

### Usage

```sh
./gateway <listen_IPv4:port> <authorizer_IPv4:port>
```

### Example

```sh
./gateway 0.0.0.0:8500 127.0.0.1:8600
```

## Black-Box Testing

Run the public test suite:

```sh
python3 public/test_gateway.py --gateway-cmd './gateway {listen} {authorizer}'
```

---

## Written Conceptual Questions

### 1. Why a single `recv()` call might only return a portion of an ISO 8583 message.

TCP is a byte-stream transport protocol without native frame boundaries. Network packets may undergo IP fragmentation or transport delays. `recv()` returns whatever data is currently available in the kernel socket receive buffer, which may represent only a fragment of a full message.

### 2. The operational distinction between a listening socket and an accepted socket.

A listening socket is a passive socket bound to a local IP address and port that listens for incoming connection requests via `listen()`. An accepted socket is an active, connected socket created by `accept()` for a specific client-server session, identified by a distinct 4-tuple.

### 3. Why a successful `send()` does not guarantee all requested bytes were transmitted.

`send()` only copies data into the operating system kernel's outbound socket transmit buffer. It returns the number of bytes accepted into the buffer, which may be less than requested if space is limited, and does not wait for TCP network ACKs from the destination.

### 4. How the gateway handles multiple persistent client connections concurrently.

The main thread executes an infinite `accept()` loop on the listening socket. For every accepted client, it spawns a dedicated worker thread (`std::thread`). Each worker opens a separate socket to the authorizer and uses `poll()` for non-blocking bidirectional relay.

### 5. The expected behavior for other active clients when one authorizer connection drops.

Because each client session operates independently within its own thread and isolated socket descriptors, an error or connection drop on one authorizer socket only terminates that specific worker thread. All other active sessions continue uninterrupted.