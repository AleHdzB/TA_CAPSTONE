#include "iso8583_parser.hpp"

#include <cctype>
#include <utility>

namespace payment_gateway {

namespace {

bool is_hex(char c) {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

unsigned hex_value(char c) {
    if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<unsigned>(10 + c - 'a');
    if (c >= 'A' && c <= 'F') return static_cast<unsigned>(10 + c - 'A');
    throw ParseError("invalid hex character");
}

std::string parse_var(const std::string& wire, std::size_t& offset,
                      std::size_t digits, std::size_t maximum) {
    if (offset > wire.size() || digits > wire.size() - offset) {
        throw ParseError("truncated length prefix");
    }

    std::size_t length = 0;
    for (std::size_t i = 0; i < digits; ++i) {
        char c = wire[offset + i];
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            throw ParseError("non-digit length prefix");
        }
        length = length * 10 + static_cast<std::size_t>(c - '0');
    }

    if (length > maximum) {
        throw ParseError("field length exceeds maximum");
    }

    if (length > wire.size() - offset - digits) {
        throw ParseError("truncated variable field");
    }

    offset += digits;
    std::string value = wire.substr(offset, length);
    offset += length;
    return value;
}

} // namespace

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    FieldTable table{};

    // Task 4: NIBSS POS Interface v1.16 supported Data Elements.
    // FIXED: maximum is the exact width. LLVAR/LLLVAR: maximum is the largest data length.
    table[2] = {FieldFormat::llvar, 19};
    table[3] = {FieldFormat::fixed, 6};
    table[4] = {FieldFormat::fixed, 12};
    table[7] = {FieldFormat::fixed, 10};
    table[11] = {FieldFormat::fixed, 6};
    table[12] = {FieldFormat::fixed, 6};
    table[13] = {FieldFormat::fixed, 4};
    table[14] = {FieldFormat::fixed, 4};
    table[18] = {FieldFormat::fixed, 4};
    table[22] = {FieldFormat::fixed, 3};
    table[25] = {FieldFormat::fixed, 2};
    table[32] = {FieldFormat::llvar, 11};
    table[35] = {FieldFormat::llvar, 37};
    table[37] = {FieldFormat::fixed, 12};
    table[39] = {FieldFormat::fixed, 2};
    table[41] = {FieldFormat::fixed, 8};
    table[42] = {FieldFormat::fixed, 15};
    table[49] = {FieldFormat::fixed, 3};
    table[55] = {FieldFormat::lllvar, 999};
    table[123] = {FieldFormat::lllvar, 999};

    return table;
}

std::string Iso8583Parser::parse_fixed(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t length) {
    if (offset > wire.size() || length > wire.size() - offset) {
        throw ParseError("truncated fixed field");
    }
    std::string value = wire.substr(offset, length);
    offset += length;
    return value;
}

std::string Iso8583Parser::parse_llvar(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t maximum) {
    return parse_var(wire, offset, 2, maximum);
}

std::string Iso8583Parser::parse_lllvar(const std::string& wire,
                                        std::size_t& offset,
                                        std::size_t maximum) {
    return parse_var(wire, offset, 3, maximum);
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire, std::size_t& offset) {
    PresenceMap present{};

    auto decode_bitmap = [&](std::size_t base_de) {
        if (offset > wire.size() || 16 > wire.size() - offset) {
            throw ParseError("truncated bitmap");
        }
        for (std::size_t i = 0; i < 16; ++i) {
            char c = wire[offset + i];
            if (!is_hex(c)) {
                throw ParseError("invalid bitmap hex character");
            }
            unsigned nibble = hex_value(c);
            for (unsigned bit = 0; bit < 4; ++bit) {
                if ((nibble & (1u << (3 - bit))) != 0u) {
                    std::size_t de = base_de + i * 4 + bit;
                    if (de < present.size()) {
                        present[de] = true;
                    }
                }
            }
        }
        offset += 16;
    };

    decode_bitmap(1);
    if (present[1]) {
        present[1] = false; // DE1 is secondary-bitmap indicator, not a data field.
        decode_bitmap(65);
    }

    return present;
}

ParsedMessage Iso8583Parser::parse(const std::string& payload) const {
    ParsedMessage result{};
    std::size_t offset = 0;

    result.mti = parse_fixed(payload, offset, 4);
    result.present = parse_bitmaps(payload, offset);

    for (std::size_t de = 2; de < result.present.size(); ++de) {
        if (!result.present[de]) {
            continue;
        }

        const FieldSpec& spec = fields_[de];
        if (spec.format == FieldFormat::unused) {
            throw ParseError("unsupported data element");
        }

        std::string value;
        switch (spec.format) {
            case FieldFormat::fixed:
                value = parse_fixed(payload, offset, spec.maximum);
                break;
            case FieldFormat::llvar:
                value = parse_llvar(payload, offset, spec.maximum);
                break;
            case FieldFormat::lllvar:
                value = parse_lllvar(payload, offset, spec.maximum);
                break;
            default:
                throw ParseError("unknown field format");
        }

        result.fields[de] = std::move(value);
    }

    if (offset != payload.size()) {
        throw ParseError("extra trailing bytes");
    }

    return result;
}

} // namespace payment_gateway
