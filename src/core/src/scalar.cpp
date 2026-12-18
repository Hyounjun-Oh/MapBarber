// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/scalar.hpp"

#include <cmath>
#include <cstring>
#include <limits>

namespace mapbarber::io {

std::size_t size_of(Scalar type) noexcept {
    switch (type) {
        case Scalar::I1: case Scalar::U1: return 1;
        case Scalar::I2: case Scalar::U2: return 2;
        case Scalar::I4: case Scalar::U4: case Scalar::F4: return 4;
        case Scalar::I8: case Scalar::U8: case Scalar::F8: return 8;
    }
    return 0;
}

std::string_view numpy_code(Scalar type) noexcept {
    static constexpr std::string_view codes[] = {"i1", "u1", "i2", "u2", "i4", "u4", "i8", "u8", "f4", "f8"};
    return codes[static_cast<int>(type)];
}

std::optional<Scalar> from_numpy_code(std::string_view code) noexcept {
    for (int i = 0; i <= static_cast<int>(Scalar::F8); ++i)
        if (numpy_code(static_cast<Scalar>(i)) == code) return static_cast<Scalar>(i);
    return std::nullopt;
}

bool is_float(Scalar type) noexcept { return type == Scalar::F4 || type == Scalar::F8; }

char pcd_kind(Scalar type) noexcept {
    if (is_float(type)) return 'F';
    switch (type) {
        case Scalar::I1: case Scalar::I2: case Scalar::I4: case Scalar::I8: return 'I';
        default: return 'U';
    }
}

std::optional<Scalar> from_pcd(char kind, int size) noexcept {
    switch (kind) {
        case 'F': return size == 4 ? std::optional(Scalar::F4) : size == 8 ? std::optional(Scalar::F8) : std::nullopt;
        case 'I':
            switch (size) { case 1: return Scalar::I1; case 2: return Scalar::I2; case 4: return Scalar::I4; case 8: return Scalar::I8; }
            return std::nullopt;
        case 'U':
            switch (size) { case 1: return Scalar::U1; case 2: return Scalar::U2; case 4: return Scalar::U4; case 8: return Scalar::U8; }
            return std::nullopt;
        default: return std::nullopt;
    }
}

namespace {
template <class T>
T read(const std::byte* where) noexcept {
    T value;
    std::memcpy(&value, where, sizeof value);
    return value;
}
template <class T>
void write(std::byte* where, T value) noexcept {
    std::memcpy(where, &value, sizeof value);
}
std::int64_t truncate(double value) noexcept {
    if (std::isnan(value)) return 0;
    const double cut = std::trunc(value);
    if (cut >= 9.2233720368547758e18) return std::numeric_limits<std::int64_t>::max();
    if (cut <= -9.2233720368547758e18) return std::numeric_limits<std::int64_t>::min();
    return static_cast<std::int64_t>(cut);
}
}  // namespace

double load(const std::byte* where, Scalar type) noexcept {
    switch (type) {
        case Scalar::I1: return read<std::int8_t>(where);
        case Scalar::U1: return read<std::uint8_t>(where);
        case Scalar::I2: return read<std::int16_t>(where);
        case Scalar::U2: return read<std::uint16_t>(where);
        case Scalar::I4: return read<std::int32_t>(where);
        case Scalar::U4: return read<std::uint32_t>(where);
        case Scalar::I8: return static_cast<double>(read<std::int64_t>(where));
        case Scalar::U8: return static_cast<double>(read<std::uint64_t>(where));
        case Scalar::F4: return read<float>(where);
        case Scalar::F8: return read<double>(where);
    }
    return 0;
}

void store(std::byte* where, Scalar type, double value) noexcept {
    switch (type) {
        case Scalar::F4: write(where, static_cast<float>(value)); return;
        case Scalar::F8: write(where, value); return;
        case Scalar::U8:
            if (value >= 9.2233720368547758e18 && !std::isnan(value)) {
                write(where, value >= 1.8446744073709552e19 ? std::numeric_limits<std::uint64_t>::max()
                                                             : static_cast<std::uint64_t>(value));
                return;
            }
            write(where, static_cast<std::uint64_t>(truncate(value)));
            return;
        default: break;
    }
    const std::int64_t whole = truncate(value);
    switch (type) {
        case Scalar::I1: write(where, static_cast<std::int8_t>(whole)); return;
        case Scalar::U1: write(where, static_cast<std::uint8_t>(whole)); return;
        case Scalar::I2: write(where, static_cast<std::int16_t>(whole)); return;
        case Scalar::U2: write(where, static_cast<std::uint16_t>(whole)); return;
        case Scalar::I4: write(where, static_cast<std::int32_t>(whole)); return;
        case Scalar::U4: write(where, static_cast<std::uint32_t>(whole)); return;
        case Scalar::I8: write(where, whole); return;
        default: return;
    }
}

}  // namespace mapbarber::io
