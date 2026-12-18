// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Scalar types of point fields, named as NumPy names them ("f4", "u2", …), and the conversions the Python
// version gets from NumPy: reading any type as double, and NumPy's unsafe cast when storing a double.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace mapbarber::io {

enum class Scalar : std::uint8_t { I1, U1, I2, U2, I4, U4, I8, U8, F4, F8 };

std::size_t size_of(Scalar type) noexcept;
std::string_view numpy_code(Scalar type) noexcept;  // "i1" … "f8"
std::optional<Scalar> from_numpy_code(std::string_view code) noexcept;
bool is_float(Scalar type) noexcept;
char pcd_kind(Scalar type) noexcept;  // 'I', 'U' or 'F'
std::optional<Scalar> from_pcd(char kind, int size) noexcept;

// Values in records are little-endian and may be unaligned, so they are copied, never dereferenced.
double load(const std::byte* where, Scalar type) noexcept;

// NumPy's unsafe cast: floats round to nearest float32 or stay double; to an integer type a value is cut
// toward zero and wraps around (300 -> 44 as uint8, -1 -> 255); NaN becomes 0.
void store(std::byte* where, Scalar type, double value) noexcept;

}  // namespace mapbarber::io
