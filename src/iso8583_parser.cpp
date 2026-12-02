#include "iso8583_parser.hpp"

#include <utility>

namespace payment_gateway {

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    FieldTable table{};

    // TODO 4: Describe the supported NIBSS Data Elements.
    // Example syntax (check the specification before entering a DE):
    // table[3] = {FieldFormat::fixed, 6};
    // For FIXED, 'maximum' is the exact field width.
    // For LLVAR/LLLVAR, 'maximum' is the largest allowed data length.

    return table;
}

std::string Iso8583Parser::parse_fixed(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t length) {
    // TODO 1: Check the remaining bytes, extract and advance the offset.
    // Secure coding hint: check 'offset > wire.size()' FIRST. Then compare
    // 'length > wire.size() - offset' to avoid addition overflow.
    (void)wire;
    (void)offset;
    (void)length;
    throw ParseError("TODO: parse_fixed");
}

std::string Iso8583Parser::parse_llvar(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t maximum) {
    // TODO 2: Read and validate a TWO-digit decimal length prefix.
    // Reject non-digits, oversized lengths and truncated values.
    (void)wire;
    (void)offset;
    (void)maximum;
    throw ParseError("TODO: parse_llvar");
}

std::string Iso8583Parser::parse_lllvar(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t maximum) {
    // TODO 2: Same operation, with a THREE-digit decimal length prefix.
    // Consider sharing a private helper with parse_llvar.
    (void)wire;
    (void)offset;
    (void)maximum;
    throw ParseError("TODO: parse_lllvar");
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire, std::size_t& offset) {
    // TODO 3: Decode primary and optional secondary ASCII-hex bitmaps.
    // Validate hex characters and guard every read against truncation.
    (void)wire;
    (void)offset;
    throw ParseError("TODO: parse_bitmaps");
}

ParsedMessage Iso8583Parser::parse(const std::string& payload) const {
    // TODO 5:
    // 1. Extract exactly four bytes of MTI.
    // 2. Decode bitmap(s).
    // 3. For each present DE, look up fields_[de].
    // 4. Dispatch to FIXED, LLVAR or LLLVAR.
    // 5. Reject unsupported DEs and extra bytes after the last field.
    // 6. Return only a complete ParsedMessage.
    (void)payload;
    throw ParseError("TODO: parse");
}

} // namespace payment_gateway
