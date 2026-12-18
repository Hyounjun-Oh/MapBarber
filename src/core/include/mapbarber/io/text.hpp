// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Number parsing the way the Python version reads text (float(), numpy.loadtxt).
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mapbarber::io::text {

// Python float(): optional sign, decimal or exponent form, inf / nan; surrounding spaces allowed.
std::optional<double> to_double(std::string_view word) noexcept;

std::vector<std::string_view> split(std::string_view line) noexcept;  // on runs of spaces and tabs

// numpy.loadtxt(lines, ndmin=2): text after '#' is dropped, blank lines skipped, every row must have the same
// number of values. Throws std::runtime_error naming the first bad line.
std::vector<std::vector<double>> loadtxt(const std::vector<std::string_view>& lines);

std::vector<std::string_view> lines(std::string_view text) noexcept;  // str.splitlines() for \n, \r\n, \r

}  // namespace mapbarber::io::text
