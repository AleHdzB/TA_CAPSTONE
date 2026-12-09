#pragma once

#include "iso8583_parser.hpp"

#include <string>

namespace payment_gateway::rb01 {

// Result of applying bank bulletin RB-01 to one decoded message.
enum class Outcome {
    not_applicable, // exempt message: no DE14, response, advice or reversal
    accepted,       // in scope, dates valid, card not expired
    format_error,   // DE13 or DE14 missing/invalid -> DE39 = 30
    expired         // transaction date after expiration month -> DE39 = 54
};

struct Decision {
    Outcome outcome = Outcome::not_applicable;
    std::string code; // "30" or "54" for a local rejection, empty otherwise
};

// RB-01 applies only to client-originated request messages (ISO function
// digit '0') that carry DE14. Responses, advices and reversals are exempt.
bool applies_to(const ParsedMessage& message);

// Pure evaluation of RB-01. The UTC calendar year at gateway receipt is an
// argument rather than read from the clock, so results are deterministic and
// unit tests do not depend on the execution date.
Decision evaluate(const ParsedMessage& message, int utc_receipt_year);

// Corresponding response MTI for a request MTI (ISO function digit + 1).
// Unchanged for the baseline 0100/0200 pairs: 0110 and 0210.
std::string response_mti(const std::string& request_mti);

} // namespace payment_gateway::rb01
