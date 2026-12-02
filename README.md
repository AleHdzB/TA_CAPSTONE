# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository begins with the **completed Day 2 TCP gateway**. Its networking
code is provided so that you can concentrate on the ISO 8583 message parser.

## What you receive

- `include/iso8583_parser.hpp`: the complete public class interface and its contracts.
- `src/iso8583_parser.cpp`: function bodies with numbered `TODO` markers.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.
- `Day_03_Student_Worksheet.md`: assignment and five secure-coding questions.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The starter **compiles**, but the parser tests intentionally fail until the
`TODO` implementations are complete.

## Important boundaries

1. The parser receives an entire ISO **payload**. Do not include the two-byte
   TCP length header in `Iso8583Parser::parse()`.
2. Use the NIBSS POS Interface v1.16 specification supplied in the lab.
   Never assume that another ISO 8583 profile has identical field formats.
   The [official NIBSS specification](https://nibss-plc.com.ng/wp-content/uploads/2023/03/pos-interface-specification-ver-1-161.pdf)
   is also available online.
3. The bitmap in this exercise uses 16 ASCII hexadecimal characters per
   64-bit bitmap. Support primary and secondary bitmaps.
4. Only decode fields. No Luhn checks, authorization logic, SQL, or response
   generation is required today.
5. Do not silently accept truncated data, unknown fields or leftover bytes.
   Throw `ParseError` and do not return partial results.
6. The Day 2 gateway continues forwarding bytes unchanged. The parser is a
   separate component; do not modify transaction contents while parsing.

Keep the given class and function signatures. Automated grading calls them
directly, so replacing the interface will make otherwise working code harder
to grade.
