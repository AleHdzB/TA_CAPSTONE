#include "rb01_expiration.hpp"

namespace payment_gateway::rb01 {
namespace {

bool is_digits(const std::string& value, std::size_t width) {
    if (value.size() != width) return false;
    for (const char character : value) {
        if (character < '0' || character > '9') return false;
    }
    return true;
}

int two_digits(const std::string& value, std::size_t offset) {
    return (value[offset] - '0') * 10 + (value[offset + 1] - '0');
}

bool is_leap_year(const int year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

bool is_real_date(const int year, const int month, const int day) {
    if (month < 1 || month > 12 || day < 1) return false;
    static constexpr int days_in_month[] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int limit = days_in_month[static_cast<std::size_t>(month - 1)];
    if (month == 2 && is_leap_year(year)) limit = 29;
    return day <= limit;
}

// ISO 8583 MTI function digit (third character): 0 = request, 1 = response.
bool is_request(const std::string& mti) {
    return mti.size() == 4 && mti[2] == '0';
}

// Advices use function digit '2'; reversals belong to message class '4'
// (second character of the MTI, e.g. 0400/0420/0430).
bool is_advice_or_reversal(const std::string& mti) {
    return mti.size() == 4 && (mti[2] == '2' || mti[1] == '4');
}

} // namespace

bool applies_to(const ParsedMessage& message) {
    return is_request(message.mti) && !is_advice_or_reversal(message.mti) &&
           message.present[14];
}

Decision evaluate(const ParsedMessage& message, const int utc_receipt_year) {
    if (!applies_to(message)) return {Outcome::not_applicable, ""};

    const std::string& de13 = message.fields[13];
    const std::string& de14 = message.fields[14];
    if (!is_digits(de13, 4) || !is_digits(de14, 4)) {
        return {Outcome::format_error, "30"};
    }

    const int transaction_month = two_digits(de13, 0);
    const int transaction_day = two_digits(de13, 2);
    const int expiration_year = 2000 + two_digits(de14, 0);
    const int expiration_month = two_digits(de14, 2);

    if (expiration_month < 1 || expiration_month > 12 ||
        !is_real_date(utc_receipt_year, transaction_month, transaction_day)) {
        return {Outcome::format_error, "30"};
    }

    // A card is valid through the last day of its expiration month.
    if (utc_receipt_year > expiration_year ||
        (utc_receipt_year == expiration_year && transaction_month > expiration_month)) {
        return {Outcome::expired, "54"};
    }
    return {Outcome::accepted, ""};
}

std::string response_mti(const std::string& request_mti) {
    std::string response = request_mti;
    if (response.size() == 4 && response[2] >= '0' && response[2] < '9') ++response[2];
    return response;
}

} // namespace payment_gateway::rb01
