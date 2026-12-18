// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/io/label_io.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <system_error>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "mapbarber/io/npy.hpp"
#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/text.hpp"
#include "mapbarber/io/zip.hpp"

namespace mapbarber::io {

namespace {
std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}
// ndarray.astype(np.uint16) of any value: cut toward zero, wrap around.
std::uint16_t as_u16(double value) {
    std::byte out[2];
    store(out, Scalar::U2, value);
    return static_cast<std::uint16_t>(load(out, Scalar::U2));
}
}  // namespace

Labels read_label_file(const std::filesystem::path& path, std::optional<std::size_t> count) {
    const std::string name = lower(path.filename().string());
    Labels out;
    std::size_t n = 0;
    if (name.ends_with(".label")) {
        std::ifstream in(path, std::ios::binary);
        if (!in) throw std::system_error(errno, std::generic_category(), "cannot open " + path.string());
        const std::string data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        n = data.size() / 4;
        out.cls = memory::Buffer<std::uint16_t>::uninitialized(n, memory::Category::Labels);
        out.inst = memory::Buffer<std::uint32_t>::uninitialized(n, memory::Category::Labels);
        for (std::size_t i = 0; i < n; ++i) {
            std::uint32_t packed;
            std::memcpy(&packed, data.data() + 4 * i, 4);
            out.cls[i] = static_cast<std::uint16_t>(packed & 0xFFFF);
            out.inst[i] = packed >> 16;
        }
    } else if (name.ends_with(".npz")) {
        const auto names = zip_names(path);
        const auto has = [&](const char* wanted) { return std::find(names.begin(), names.end(), std::string(wanted) + ".npy") != names.end(); };
        if (names.empty()) throw std::runtime_error(path.string() + ": an empty archive");
        const auto cls = read_npz(path, has("cls") ? "cls" : names.front().substr(0, names.front().rfind(".npy")));
        n = cls.count();
        out.cls = memory::Buffer<std::uint16_t>::uninitialized(n, memory::Category::Labels);
        for (std::size_t i = 0; i < n; ++i) out.cls[i] = as_u16(cls.value(i));
        out.inst = memory::Buffer<std::uint32_t>::zeros(n, memory::Category::Labels);
        if (has("inst")) {
            const auto inst = read_npz(path, "inst");
            if (inst.count() != n) throw std::runtime_error(path.string() + ": classes and objects of different lengths");
            for (std::size_t i = 0; i < n; ++i) out.inst[i] = static_cast<std::uint32_t>(inst.value(i));
        }
    } else {
        std::vector<double> values;
        if (name.ends_with(".npy")) {
            const auto array = read_npy(path);
            for (std::size_t i = 0; i < array.count(); ++i) values.push_back(array.value(i));
        } else {
            std::ifstream in(path, std::ios::binary);
            if (!in) throw std::system_error(errno, std::generic_category(), "cannot open " + path.string());
            const std::string data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            for (const auto& row : text::loadtxt(text::lines(data)))
                values.insert(values.end(), row.begin(), row.end());
        }
        n = values.size();
        out.cls = memory::Buffer<std::uint16_t>::uninitialized(n, memory::Category::Labels);
        out.inst = memory::Buffer<std::uint32_t>::zeros(n, memory::Category::Labels);
        for (std::size_t i = 0; i < n; ++i) out.cls[i] = as_u16(values[i]);
    }
    if (count && n != *count)
        throw std::runtime_error("the label file holds " + std::to_string(n) + " labels but the cloud has " +
                                 std::to_string(*count) + " points");
    return out;
}

void write_label_file(const std::filesystem::path& path, std::span<const std::uint16_t> cls,
                      std::span<const std::uint32_t> inst) {
    if (!lower(path.filename().string()).ends_with(".label")) {  // a MapBarber sidecar archive
        auto none = memory::Buffer<std::uint32_t>::zeros(inst.empty() ? cls.size() : 0, memory::Category::Scratch);
        write_npz_compressed(path, {{"cls", {cls.size()}, Scalar::U2, cls.data()}, {"inst", {cls.size()}, Scalar::U4, inst.empty() ? none.data() : inst.data()}});
        return;
    }
    write_replacing(path, [&](std::ostream& out) {
        std::vector<std::uint32_t> packed(cls.size());
        for (std::size_t i = 0; i < cls.size(); ++i)
            packed[i] = static_cast<std::uint32_t>(cls[i]) | ((inst.empty() ? 0u : inst[i]) << 16);
        out.write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(packed.size() * 4));
    });
}

}  // namespace mapbarber::io
