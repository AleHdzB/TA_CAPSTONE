# ISO 8583 Parser - C++17

## GitHub Repository

https://github.com/AleHdzB/TA_CAPSTONE

## Secure Coding Questions

### 1. Why is it unsafe to call `substr(offset, 6)` without checking the remaining length?

If only 5 bytes remain, calling `substr(offset, 6)` returns only those 5 bytes instead of throwing an error. If the parser accepts this incomplete field, it can lose track of the correct position and incorrectly read the following fields.

Before extracting the data, I would check that the offset is valid and that enough bytes remain:

```cpp
if (offset > wire.size() || length > wire.size() - offset) {
    throw ParseError("Not enough bytes remaining");
}
```

This ensures the parser never reads beyond the available data.

### 2. Why can `offset + length > wire.size()` be unsafe when using `std::size_t`?

`std::size_t` is an unsigned integer type, so adding a very large length to the offset can cause integer overflow. The result can wrap around to a smaller number, making the bounds check incorrectly pass.

To avoid this, I would check the remaining length using subtraction instead of addition:

```cpp
if (offset > wire.size() || length > wire.size() - offset) {
    throw ParseError("Invalid field length");
}
```

This prevents integer overflow and ensures the requested length fits inside the buffer.

### 3. What happens when 24 bytes are copied into `char buffer[16]`?

Copying 24 bytes into a buffer that only holds 16 bytes causes a buffer overflow. The extra 8 bytes overwrite memory outside the buffer, potentially corrupting other variables or important program data.

Under certain conditions, an attacker could use this memory corruption to overwrite a return address or other control data and execute arbitrary code.

One way to prevent this is to validate the input length before copying and make sure it never exceeds the buffer's capacity. Using safer C++ containers and bounds-checked operations can also help prevent this type of error.

### 4. What is the risk of copying `declared_length` bytes into a 32-byte vector?

If `declared_length` is greater than 32, `std::memcpy` writes beyond the allocated vector and can corrupt other memory on the heap.

Before copying, I would validate that the length prefix contains only decimal digits, check that the declared length does not exceed the maximum allowed by the specification, and make sure enough bytes remain in the input payload.

I would also ensure the length does not exceed the destination buffer's capacity. If the field is larger than the available buffer, I would reject the message or allocate a properly sized buffer after validating the length.

### 5. Why is `std::printf(received_text)` unsafe, and what precautions should be taken when logging untrusted strings?

Passing received text directly to `printf` is unsafe because the function treats the input as a format string. An attacker could include format specifiers such as `%x`, `%s`, or `%n` to potentially expose memory or modify it.

Using `std::printf("%s", received_text)` is safer because the format string is fixed, so the received text is treated as data instead of formatting instructions.

When logging untrusted strings, I would also escape control characters and line breaks to prevent log injection. I would avoid logging sensitive payment information, such as full card numbers or PIN blocks, and ensure the string is properly terminated or its length is explicitly limited before logging.