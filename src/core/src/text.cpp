// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/text.hpp"

#include <charconv>
#include <stdexcept>

namespace mapbarber::io::text {

namespace {
bool space(char c) noexcept { return c == ' ' || c == '\t' || c == '\v' || c == '\f' || c == '\r' || c == '\n'; }
}  // namespace

std::optional<double> to_double(std::string_view word) noexcept {
    while (!word.empty() && space(word.front())) word.remove_prefix(1);
    while (!word.empty() && space(word.back())) word.remove_suffix(1);
    bool negative = false;
    if (!word.empty() && (word.front() == '+' || word.front() == '-')) {
        negative = word.front() == '-';
        word.remove_prefix(1);
        if (!word.empty() && (word.front() == '+' || word.front() == '-')) return std::nullopt;
    }
    if (word.empty()) return std::nullopt;
    double value = 0;
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
    if (error != std::errc() || end != word.data() + word.size()) {
        // from_chars rejects a bare "5." or ".5" only in odd locales; Python also takes "1e5" etc. — all handled above.
        return std::nullopt;
    }
    return negative ? -value : value;
}

std::vector<std::string_view> split(std::string_view line) noexcept {
    std::vector<std::string_view> words;
    std::size_t at = 0;
    while (at < line.size()) {
        while (at < line.size() && space(line[at])) ++at;
        const std::size_t start = at;
        while (at < line.size() && !space(line[at])) ++at;
        if (at > start) words.push_back(line.substr(start, at - start));
    }
    return words;
}

std::vector<std::string_view> lines(std::string_view text) noexcept {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (text[at] == '\n' || text[at] == '\r') {
            out.push_back(text.substr(start, at - start));
            if (text[at] == '\r' && at + 1 < text.size() && text[at + 1] == '\n') ++at;
            start = at + 1;
        }
    }
    if (start < text.size()) out.push_back(text.substr(start));
    return out;
}

std::vector<std::vector<double>> loadtxt(const std::vector<std::string_view>& rows) {
    std::vector<std::vector<double>> out;
    for (std::size_t number = 0; number < rows.size(); ++number) {
        std::string_view line = rows[number];
        if (const auto hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        const auto words = split(line);
        if (words.empty()) continue;
        std::vector<double> values;
        values.reserve(words.size());
        for (const auto word : words) {
            const auto value = to_double(word);
            if (!value) throw std::runtime_error("could not read '" + std::string(word) + "' as a number on line " + std::to_string(number + 1));
            values.push_back(*value);
        }
        if (!out.empty() && values.size() != out.front().size())
            throw std::runtime_error("line " + std::to_string(number + 1) + " has " + std::to_string(values.size()) +
                                     " values, the first row had " + std::to_string(out.front().size()));
        out.push_back(std::move(values));
    }
    return out;
}

}  // namespace mapbarber::io::text
