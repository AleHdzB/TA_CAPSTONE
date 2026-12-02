# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository contains a minimal ISO 8583 payload parser built on top of the
provided Day 2 TCP gateway reference.

## What is included

- `include/iso8583_parser.hpp`: public parser interface and contracts.
- `src/iso8583_parser.cpp`: ISO 8583 parser implementation.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.

## Build and test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Run a single public parser test:

```sh
./build/parser_tests fixed
./build/parser_tests llvar
./build/parser_tests lllvar
./build/parser_tests bitmap
./build/parser_tests message
```

## Parser scope

- The parser receives an entire ISO 8583 **payload**. Do not include the
  2-byte TCP length header in `Iso8583Parser::parse()`.
- Bitmap encoding is ASCII hexadecimal: 16 hex characters per 64-bit bitmap.
  Primary and secondary bitmaps are supported. Bit 1 indicates a secondary
  bitmap follows; it is not parsed as DE1.
- Supported field formats: `FIXED`, `LLVAR`, and `LLLVAR`.
- The NIBSS POS Interface v1.16 Data Elements configured in `nibss_fields()`
  are: 2, 3, 4, 7, 11, 12, 13, 14, 18, 22, 25, 32, 35, 37, 39, 41, 42, 49, 55,
  123. DE55 is treated as opaque data (internal EMV tags are not decoded).
- Invalid messages throw `ParseError`. The parser does not return partially
  parsed messages, does not silently accept truncated/unknown/trailing data,
  and keeps cursor arithmetic within bounds.

## Submission (as stated in the assignment PDF)

Publish your project in a Git repository of your choice (GitHub, GitLab, or
another provider). Submit its clone URL. The instructor will clone the
repository, build it with CMake, run public and additional grading checks, and
evaluate your five written answers.

Do not submit binaries or a ZIP instead of the repository URL.

## Secure coding questions (25 points)

Answer in your own words. Each question is worth 5 points.

1. A FIXED field contains only five bytes, but its specification requires six.
   Why is it unsafe to call `substr(offset, 6)` without first checking the
   remaining length? Describe a safe bounds check.
2. Why can `if (offset + length > wire.size())` be an unsafe bounds check when
   `offset` and `length` use `std::size_t`? Write an equivalent check that
   avoids integer overflow.
3. A function copies 24 incoming bytes into `char buffer[16]`. Explain the
   memory-safety violation and how memory corruption might, under some
   conditions, lead to arbitrary code execution. Name one coding-level defense.
4. A parser allocates `std::vector<char> buffer(32)` and then calls
   `std::memcpy(buffer.data(), input, declared_length)`, where
   `declared_length` comes from the incoming message. Identify the buffer
   overflow risk and explain which checks must happen before the copy.
5. A developer writes `std::printf(received_text)` to log an ISO 8583 field.
   Explain how an attacker could abuse this format-string injection mistake.
   Why is `std::printf("%s", received_text)` safer, and what additional
   precautions are needed when logging untrusted strings?
