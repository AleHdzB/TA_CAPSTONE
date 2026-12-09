// Automated RB-01 unit tests. All dates are supplied explicitly; the tests
// never read the system clock.
#include "rb01_expiration.hpp"

#include <iostream>
#include <string>

using payment_gateway::ParsedMessage;
using payment_gateway::rb01::Decision;
using payment_gateway::rb01::Outcome;
using payment_gateway::rb01::applies_to;
using payment_gateway::rb01::evaluate;
using payment_gateway::rb01::response_mti;

namespace {

int checks = 0;
int failures = 0;
const std::string no_code;

ParsedMessage make_message(const std::string& mti, const std::string& de13,
                           const std::string& de14,
                           const std::string& processing_code = "000000",
                           const bool with_de13 = true,
                           const bool with_de14 = true) {
    ParsedMessage message;
    message.mti = mti;
    message.present[3] = true;
    message.fields[3] = processing_code;
    if (with_de13) {
        message.present[13] = true;
        message.fields[13] = de13;
    }
    if (with_de14) {
        message.present[14] = true;
        message.fields[14] = de14;
    }
    return message;
}

const char* outcome_name(const Outcome outcome) {
    switch (outcome) {
        case Outcome::not_applicable: return "not_applicable";
        case Outcome::accepted:       return "accepted";
        case Outcome::format_error:   return "format_error";
        case Outcome::expired:        return "expired";
    }
    return "unknown";
}

void expect(const std::string& name, const Decision& decision,
            const Outcome expected_outcome, const std::string& expected_code) {
    ++checks;
    if (decision.outcome == expected_outcome && decision.code == expected_code) {
        std::cout << "PASS " << name << '\n';
        return;
    }
    ++failures;
    std::cout << "FAIL " << name << ": expected " << outcome_name(expected_outcome)
              << "/" << (expected_code.empty() ? "-" : expected_code) << ", got "
              << outcome_name(decision.outcome) << "/"
              << (decision.code.empty() ? "-" : decision.code) << '\n';
}

void expect_mti(const std::string& request_mti, const std::string& expected) {
    ++checks;
    const std::string actual = response_mti(request_mti);
    if (actual == expected) {
        std::cout << "PASS response_mti " << request_mti << " -> " << actual << '\n';
    } else {
        ++failures;
        std::cout << "FAIL response_mti " << request_mti << ": expected " << expected
                  << ", got " << actual << '\n';
    }
}

void expect_bool(const std::string& name, const bool actual, const bool expected) {
    ++checks;
    if (actual == expected) {
        std::cout << "PASS " << name << '\n';
    } else {
        ++failures;
        std::cout << "FAIL " << name << ": expected " << expected << ", got " << actual << '\n';
    }
}

} // namespace

int main() {
    // Fixed receipt years: 2024 is a leap year, 2025 is not.
    constexpr int year = 2024;
    constexpr int next_year = 2025;

    // Valid cards and expiration-month boundaries.
    expect("valid card, before expiration month",
           evaluate(make_message("0100", "0620", "2412"), year), Outcome::accepted, no_code);
    expect("valid card, same expiration month",
           evaluate(make_message("0100", "1215", "2412"), year), Outcome::accepted, no_code);
    expect("valid card, last day of expiration month",
           evaluate(make_message("0200", "1231", "2412"), year), Outcome::accepted, no_code);
    expect("leap day valid in leap receipt year",
           evaluate(make_message("0100", "0229", "2412"), year), Outcome::accepted, no_code);

    // Expired cards: next month in the same year and after a year boundary.
    expect("expired card, next month of same year",
           evaluate(make_message("0100", "0205", "2401"), year), Outcome::expired, "54");
    expect("expired card, receipt year after expiration year",
           evaluate(make_message("0200", "0105", "2412"), next_year), Outcome::expired, "54");
    expect("expired card, January after December expiration",
           evaluate(make_message("0100", "0101", "2312"), year), Outcome::expired, "54");

    // Invalid DE13 calendar dates and malformed fields -> DE39 = 30.
    expect("invalid DE13 April 31",
           evaluate(make_message("0100", "0431", "2412"), year), Outcome::format_error, "30");
    expect("invalid DE13 February 30",
           evaluate(make_message("0100", "0230", "2412"), year), Outcome::format_error, "30");
    expect("invalid DE13 February 29 in non-leap year",
           evaluate(make_message("0100", "0229", "2512"), next_year), Outcome::format_error, "30");
    expect("invalid DE13 non-digits",
           evaluate(make_message("0100", "06AB", "2412"), year), Outcome::format_error, "30");
    expect("invalid DE13 wrong length",
           evaluate(make_message("0100", "123", "2412"), year), Outcome::format_error, "30");
    expect("missing DE13 in scope",
           evaluate(make_message("0100", "", "2412", "000000", false), year),
           Outcome::format_error, "30");

    // Invalid DE14 -> DE39 = 30.
    expect("invalid DE14 month 13",
           evaluate(make_message("0100", "0620", "2413"), year), Outcome::format_error, "30");
    expect("invalid DE14 month 00",
           evaluate(make_message("0100", "0620", "2400"), year), Outcome::format_error, "30");
    expect("invalid DE14 non-digits",
           evaluate(make_message("0100", "0620", "24AB"), year), Outcome::format_error, "30");
    expect("invalid DE14 wrong length",
           evaluate(make_message("0100", "0620", "241"), year), Outcome::format_error, "30");

    // Requests without DE14 keep existing behavior (rule not applied).
    expect("request without DE14 is exempt even with a bad DE13",
           evaluate(make_message("0100", "9999", "", "000000", true, false), year),
           Outcome::not_applicable, no_code);

    // Exempt message types: responses, advices and reversals.
    expect("authorization response is exempt",
           evaluate(make_message("0110", "0431", "2412"), year), Outcome::not_applicable, no_code);
    expect("authorization advice is exempt",
           evaluate(make_message("0120", "0105", "2401"), year), Outcome::not_applicable, no_code);
    expect("financial advice is exempt",
           evaluate(make_message("0220", "0105", "2401"), year), Outcome::not_applicable, no_code);
    expect("financial advice response is exempt",
           evaluate(make_message("0230", "0105", "2401"), year), Outcome::not_applicable, no_code);
    expect("reversal request is exempt",
           evaluate(make_message("0400", "0105", "2401"), year), Outcome::not_applicable, no_code);
    expect("reversal advice is exempt",
           evaluate(make_message("0420", "0105", "2401"), year), Outcome::not_applicable, no_code);
    expect("reversal response is exempt",
           evaluate(make_message("0430", "0105", "2401"), year), Outcome::not_applicable, no_code);

    // Applicability is by MTI function, not by processing code or the two
    // MTIs that already had a local decision.
    expect("financial request with a different processing code",
           evaluate(make_message("0200", "0620", "2412", "123456"), year),
           Outcome::accepted, no_code);
    expect("other request type is in scope",
           evaluate(make_message("0300", "0620", "2312", "999999"), year),
           Outcome::expired, "54");
    expect("processing code does not exempt an expired card",
           evaluate(make_message("0200", "0205", "2401", "654321"), year),
           Outcome::expired, "54");

    // Expiration years are interpreted as 2000-2099.
    expect("year 2099 card still valid in 2099",
           evaluate(make_message("0100", "1231", "9912"), 2099), Outcome::accepted, no_code);
    expect("year 2098 card expired in 2099",
           evaluate(make_message("0100", "0101", "9812"), 2099), Outcome::expired, "54");

    // Helper predicates and response MTI mapping.
    expect_bool("applies_to 0100 carrying DE14",
                applies_to(make_message("0100", "0620", "2412")), true);
    expect_bool("applies_to response with DE14",
                applies_to(make_message("0110", "0620", "2412")), false);
    expect_bool("applies_to request without DE14",
                applies_to(make_message("0100", "0620", "", "000000", true, false)), false);
    expect_mti("0100", "0110");
    expect_mti("0200", "0210");
    expect_mti("0160", "0170");

    std::cout << "RB-01 tests: " << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
}
