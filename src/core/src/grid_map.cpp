// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/maps/grid_map.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <variant>

#include "mapbarber/io/safe_write.hpp"
#include "mapbarber/io/text.hpp"
#include "mapbarber/memory/bitset.hpp"
#include "mapbarber/memory/mapped_file.hpp"

namespace mapbarber::maps {

namespace fs = std::filesystem;

namespace {
constexpr std::size_t kMaxSide = 100'000;
std::function<GreyImage(const fs::path&)> read_picture_;
std::function<void(const fs::path&, const std::string&, const GreyImage&)> write_picture_;

bool blank(char c) { return std::isspace(static_cast<unsigned char>(c)); }
std::string_view trimmed(std::string_view text) {
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    return text;
}
std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}
bool described(const fs::path& path) { return lower(path.extension().string()) == ".yaml" || lower(path.extension().string()) == ".yml"; }

std::string_view without_comment(std::string_view line) {
    char quote = 0;
    for (std::size_t k = 0; k < line.size(); ++k) {
        if (quote) quote = line[k] == quote ? 0 : quote;
        else if (line[k] == '"' || line[k] == '\'') quote = line[k];
        else if (line[k] == '#' && (k == 0 || blank(line[k - 1]))) return line.substr(0, k);
    }
    return line;
}

// As Python writes a float: the shortest digits that read back the same, with an exponent only below 1e-4 or from 1e16.
std::string number_text(double value) {
    char text[400];
    const double size = std::abs(value);
    const bool plain = value == 0 || (size >= 1e-4 && size < 1e16);
    std::string out(text, std::to_chars(text, text + sizeof text, value, plain ? std::chars_format::fixed : std::chars_format::scientific).ptr);
    return out.find_first_not_of("-0123456789") == std::string::npos ? out + ".0" : out;
}

struct Value {
    std::string text;           // of a word or a number, as it is to be written again
    std::optional<double> number;
    std::vector<double> list;
};
std::optional<double> number_of(std::string_view text) {
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    double value = 0;
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), value);
    return problem == std::errc() && end == text.data() + text.size() && !text.empty() ? std::optional(value) : std::nullopt;
}
std::map<std::string, Value> parse(std::string_view text) {  // flat `key: value` lines
    std::map<std::string, Value> out;
    while (!text.empty()) {
        const auto end = text.find_first_of("\r\n");
        const std::string_view line = trimmed(without_comment(text.substr(0, end)));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        const auto colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view value = trimmed(line.substr(colon + 1));
        Value& entry = out[std::string(trimmed(line.substr(0, colon)))] = {};
        if (!value.empty() && value.front() == '[') {
            while (!value.empty()) {
                const auto comma = value.find(',');
                std::string_view item = value.substr(0, comma);
                value.remove_prefix(comma == std::string_view::npos ? value.size() : comma + 1);
                while (!item.empty() && (blank(item.front()) || item.front() == '[')) item.remove_prefix(1);
                while (!item.empty() && (blank(item.back()) || item.back() == ']')) item.remove_suffix(1);
                if (item.empty()) continue;
                const auto number = number_of(item);
                if (!number) throw std::runtime_error("the YAML file holds a list that is not made of numbers");
                entry.list.push_back(*number);
            }
            continue;
        }
        while (!value.empty() && (value.front() == '"' || value.front() == '\'')) value.remove_prefix(1);
        while (!value.empty() && (value.back() == '"' || value.back() == '\'')) value.remove_suffix(1);
        entry.number = number_of(value);
        const bool whole = !value.empty() && value.find_first_not_of("+-0123456789") == std::string_view::npos;
        entry.text = entry.number && !whole ? number_text(*entry.number) : std::string(value);
    }
    return out;
}

GreyImage read_picture(const fs::path& path) {
    if (!fs::is_regular_file(path)) throw std::runtime_error("cannot open " + path.string());
    if (lower(path.extension().string()) == ".pgm") return read_pgm(path);
    if (!read_picture_) throw std::runtime_error("cannot read image: " + path.string());
    return read_picture_(path);
}

// What every grey means, and which grey every state is written as.
std::array<std::uint8_t, 256> meanings(const std::string& mode, bool negate, double occupied_above, double free_below) {
    std::array<std::uint8_t, 256> out;
    for (std::size_t grey = 0; grey < 256; ++grey) {
        const bool raw = mode == "raw", known = !raw || grey <= 100;
        const double level = static_cast<double>(grey) / (raw ? 100.0 : 255.0), occupancy = raw || negate ? level : 1.0 - level;
        out[grey] = kUnknown;
        if (known && occupancy > occupied_above) out[grey] = kOccupied;
        if (known && occupancy < free_below) out[grey] = kFree;
    }
    return out;
}
std::array<std::uint8_t, 3> shades(const std::string& mode, bool negate, double occupied_above, double free_below) {
    if (mode == "raw") return {0, 100, 255};
    const bool usual = free_below <= 50.0 / 255.0 && 50.0 / 255.0 <= occupied_above;
    std::array<std::uint8_t, 3> out = {254, 0, usual ? std::uint8_t{205} : static_cast<std::uint8_t>(std::nearbyint(255 * (1.0 - (free_below + occupied_above) / 2)))};
    if (negate)
        for (auto& grey : out) grey = static_cast<std::uint8_t>(255 - grey);
    return out;
}
}  // namespace

void set_picture_functions(std::function<GreyImage(const fs::path&)> read, std::function<void(const fs::path&, const std::string&, const GreyImage&)> write) {
    read_picture_ = std::move(read), write_picture_ = std::move(write);
}

GreyImage read_pgm(const fs::path& path) {
    if (!fs::is_regular_file(path)) throw std::runtime_error("cannot open " + path.string());
    const auto file = memory::MappedFile::open(path);
    const std::string_view data(reinterpret_cast<const char*>(file.bytes().data()), file.bytes().size());
    std::size_t at = 0;
    const auto token = [&](bool header) {
        for (;;) {
            while (at < data.size() && blank(data[at])) ++at;
            if (at >= data.size()) throw std::runtime_error(header ? "the PGM header is incomplete" : "the PGM file is shorter than its header says");
            if (!header || data[at] != '#') break;
            at = data.find('\n', at);
            if (at == std::string_view::npos) throw std::runtime_error("the PGM header is incomplete");
        }
        const std::size_t from = at;
        while (at < data.size() && !blank(data[at])) ++at;
        return data.substr(from, at - from);
    };
    const std::string_view magic = token(true);
    std::size_t numbers[3];  // width, height, peak
    for (auto& number : numbers) {
        const auto text = token(true);
        const auto value = number_of(text);
        if (!value || *value != std::floor(*value)) throw std::runtime_error("the PGM header does not hold a width, height and maximum value");
        if (!(*value > 0 && *value <= static_cast<double>(kMaxSide))) throw std::runtime_error("unusable PGM dimensions");
        number = static_cast<std::size_t>(*value);
    }
    const auto [width, height, peak] = numbers;
    if (peak >= 65536) throw std::runtime_error("unusable PGM dimensions");
    GreyImage out{width, height, {}};
    const std::size_t count = width * height, wide = peak > 255 ? 2 : 1;
    const auto grey = [&](double value) { return static_cast<std::uint8_t>(static_cast<std::int64_t>(std::nearbyint(value * (255.0 / static_cast<double>(peak))))); };
    if (magic == "P5") {
        if (data.size() < at + 1 || data.size() - (at + 1) < count * wide) throw std::runtime_error("the PGM file is shorter than its header says");
        out.pixels = memory::Buffer<std::uint8_t>::uninitialized(count, memory::Category::Points);
        const auto* from = reinterpret_cast<const std::uint8_t*>(data.data()) + at + 1;
        if (peak == 255) std::memcpy(out.pixels.data(), from, count);
        else for (std::size_t k = 0; k < count; ++k) out.pixels[k] = grey(wide == 2 ? from[2 * k] * 256 + from[2 * k + 1] : from[k]);
    } else if (magic == "P2") {
        if (data.size() - at < count) throw std::runtime_error("the PGM file is shorter than its header says");  // a digit a pixel at least
        out.pixels = memory::Buffer<std::uint8_t>::uninitialized(count, memory::Category::Points);
        for (std::size_t k = 0; k < count; ++k) {
            const auto value = number_of(token(false));
            if (!value) throw std::runtime_error("the PGM file holds something that is not a number");
            out.pixels[k] = grey(*value);
        }
    } else {
        throw std::runtime_error("only greyscale PGM images (P2, P5) are supported");
    }
    return out;
}

GridCell snap_angle(GridCell start, GridCell end) {
    const std::int64_t dr = end[0] - start[0], dc = end[1] - start[1];
    if (!dr && !dc) return end;
    constexpr double kEighth = 3.14159265358979323846 / 4;
    const double angle = std::nearbyint(std::atan2(static_cast<double>(dr), static_cast<double>(dc)) / kEighth) * kEighth;
    const double along = static_cast<double>(dr) * std::sin(angle) + static_cast<double>(dc) * std::cos(angle);
    return {start[0] + static_cast<std::int64_t>(std::nearbyint(along * std::sin(angle))), start[1] + static_cast<std::int64_t>(std::nearbyint(along * std::cos(angle)))};
}

std::array<GridCell, 2> shape_corners(GridCell start, GridCell end, bool square, bool centred) {
    std::int64_t dr = end[0] - start[0], dc = end[1] - start[1];
    if (square) {
        const std::int64_t side = std::max(std::abs(dr), std::abs(dc));
        dr = dr >= 0 ? side : -side, dc = dc >= 0 ? side : -side;
    }
    return {centred ? GridCell{start[0] - dr, start[1] - dc} : start, GridCell{start[0] + dr, start[1] + dc}};
}

// ---- documents

GridMap::GridMap(std::size_t rows, std::size_t columns, double resolution, std::uint8_t state) : rows_(rows), columns_(columns), resolution_(resolution) {
    if (!(resolution > 0)) throw std::runtime_error("the map resolution must be greater than zero");
    if (!rows || !columns || rows > kMaxSide || columns > kMaxSide || rows * columns > 0xFFFFFFFFu) throw std::runtime_error("a grid of " + std::to_string(columns) + " x " + std::to_string(rows) + " cells cannot be edited");
    cells_ = memory::Buffer<std::uint8_t>::uninitialized(rows * columns, memory::Category::Points);
    std::fill(cells_.begin(), cells_.end(), state);
    counts_.at(state) = cells_.size();
}

GridMap::GridMap(const algo::GridCells& cells) : GridMap(cells.height, cells.width, cells.resolution) {
    origin_ = cells.origin;
    std::copy(cells.cells.begin(), cells.cells.end(), cells_.begin());
    count_all();
}

std::unique_ptr<GridMap> GridMap::load(const fs::path& path) {
    std::map<std::string, Value> meta;
    fs::path image = path;
    const auto read = [](const fs::path& from) {
        std::ifstream in(from, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + from.string());
        return parse(std::string(std::istreambuf_iterator<char>(in), {}));
    };
    if (described(path)) {
        meta = read(path);
        if (!meta.count("image")) throw std::runtime_error("the YAML file has no 'image' entry, so it is not a map description");
        image = meta["image"].text;
        if (!image.is_absolute()) image = fs::absolute(path).parent_path() / image;
    } else if (fs::path beside = fs::path(path).replace_extension(".yaml"); fs::is_regular_file(beside)) {
        auto found = read(beside);
        if (fs::path(found["image"].text).filename() == path.filename()) return load(beside);
    }
    auto picture = read_picture(image);
    std::unique_ptr<GridMap> out(new GridMap());
    out->path_ = path, out->rows_ = picture.height, out->columns_ = picture.width;
    if (picture.pixels.size() > 0xFFFFFFFFu) throw std::runtime_error("the map is too large to edit");
    if (const auto found = meta.find("resolution"); found != meta.end() && found->second.number && *found->second.number != 0) out->resolution_ = *found->second.number;
    else if (found != meta.end()) throw std::runtime_error("the map resolution must be greater than zero");
    if (!(out->resolution_ > 0)) throw std::runtime_error("the map resolution must be greater than zero");
    if (const auto found = meta.find("origin"); found != meta.end()) std::copy_n(found->second.list.begin(), std::min<std::size_t>(3, found->second.list.size()), out->origin_.begin());
    if (const auto found = meta.find("negate"); found != meta.end() && found->second.number) out->negate_ = *found->second.number != 0;
    if (const auto found = meta.find("mode"); found != meta.end()) out->mode_ = found->second.text;
    for (const auto& [key, value, text] : {std::tuple{"occupied_thresh", &out->occupied_above_, &out->occupied_text_}, {"free_thresh", &out->free_below_, &out->free_text_}})
        if (const auto found = meta.find(key); found != meta.end()) {
            if (!found->second.number) throw std::runtime_error(std::string("the YAML file has no number for ") + key);
            *value = *found->second.number, *text = found->second.text;
        }
    const auto meaning = meanings(out->mode_, out->negate_, out->occupied_above_, out->free_below_);
    out->cells_ = memory::Buffer<std::uint8_t>::uninitialized(picture.pixels.size(), memory::Category::Points);
    out->pixels_ = memory::Buffer<std::uint8_t>::uninitialized(picture.pixels.size(), memory::Category::Points);
    for (std::size_t row = 0; row < out->rows_; ++row) {
        const std::uint8_t* from = picture.pixels.data() + (out->rows_ - 1 - row) * out->columns_;
        std::copy_n(from, out->columns_, out->pixels_.data() + row * out->columns_);
        for (std::size_t c = 0; c < out->columns_; ++c) out->cells_[row * out->columns_ + c] = meaning[from[c]];
    }
    out->count_all();
    return out;
}

void GridMap::count_all() {
    counts_ = {};
    for (const auto state : cells_.span()) ++counts_[state];
}

std::array<double, 2> GridMap::world(double row, double column) const noexcept {
    const double x = (column + 0.5) * resolution_, y = (row + 0.5) * resolution_, c = std::cos(origin_[2]), s = std::sin(origin_[2]);
    return {origin_[0] + c * x - s * y, origin_[1] + s * x + c * y};
}

GridCell GridMap::cell_at(double x, double y) const noexcept {
    const double c = std::cos(origin_[2]), s = std::sin(origin_[2]), dx = x - origin_[0], dy = y - origin_[1];
    return {static_cast<std::int64_t>(std::floor((-s * dx + c * dy) / resolution_)), static_cast<std::int64_t>(std::floor((c * dx + s * dy) / resolution_))};
}

algo::GridCells GridMap::copy() const {
    algo::GridCells out;
    out.cells.assign(cells_.begin(), cells_.end());
    out.width = columns_, out.height = rows_, out.resolution = resolution_, out.origin = origin_;
    return out;
}

// ---- changes

std::size_t GridMap::change(std::size_t from, std::size_t count, std::uint8_t state) {
    std::size_t changed = 0;
    for (std::size_t k = from; k < from + count; ++k) {
        const std::uint8_t was = cells_[k];
        if (was == state) continue;
        if (auto& runs = open_.runs; !runs.empty() && runs.back().was == was && std::size_t{runs.back().from} + runs.back().count == k) ++runs.back().count;
        else runs.push_back({static_cast<std::uint32_t>(k), 1, was});
        cells_[k] = state, --counts_[was], ++counts_[state], ++changed;
    }
    return changed;
}

std::size_t GridMap::block(std::int64_t row, std::int64_t column, std::int64_t rows, std::int64_t columns, std::uint8_t state) {
    const std::int64_t top = std::min<std::int64_t>(row + rows, static_cast<std::int64_t>(rows_)), right = std::min<std::int64_t>(column + columns, static_cast<std::int64_t>(columns_));
    row = std::max<std::int64_t>(row, 0), column = std::max<std::int64_t>(column, 0);
    std::size_t changed = 0;
    if (column < right)
        for (; row < top; ++row) changed += change(static_cast<std::size_t>(row) * columns_ + static_cast<std::size_t>(column), static_cast<std::size_t>(right - column), state);
    return changed;
}

std::size_t GridMap::stamp(GridCell centre, int size, std::uint8_t state) {
    const Step step(*this);
    return block(centre[0] - size / 2, centre[1] - size / 2, size, size, state);
}

std::size_t GridMap::line(GridCell from, GridCell to, int size, std::uint8_t state) {
    const Step step(*this);
    const std::int64_t steps = std::max(std::abs(to[0] - from[0]), std::abs(to[1] - from[1]));
    std::size_t changed = 0;
    for (std::int64_t k = 0; k <= steps; ++k) {  // numpy.linspace, rounded half to even
        GridCell at = to;
        if (k < steps)
            for (std::size_t a = 0; a < 2; ++a) at[a] = static_cast<std::int64_t>(std::nearbyint(static_cast<double>(k) * (static_cast<double>(to[a] - from[a]) / static_cast<double>(steps)) + static_cast<double>(from[a])));
        changed += block(at[0] - size / 2, at[1] - size / 2, size, size, state);
    }
    return changed;
}

std::size_t GridMap::rectangle(GridCell a, GridCell b, std::uint8_t state) {
    const Step step(*this);
    const std::int64_t low = std::min(a[0], b[0]), left = std::min(a[1], b[1]);
    return block(low, left, std::max(a[0], b[0]) - low + 1, std::max(a[1], b[1]) - left + 1, state);
}

std::size_t GridMap::flood(GridCell from, std::uint8_t state) {
    if (!holds(from)) return 0;
    const std::size_t start = static_cast<std::size_t>(from[0]) * columns_ + static_cast<std::size_t>(from[1]);
    const std::uint8_t was = cells_[start];
    if (was == state) return 0;
    const Step step(*this);
    std::vector<std::size_t> open{start};  // a cell of each stretch still to be looked at
    std::size_t changed = 0;
    while (!open.empty()) {
        const std::size_t at = open.back(), row = at / columns_, begin = row * columns_, end = begin + columns_;
        open.pop_back();
        if (cells_[at] != was) continue;
        std::size_t low = at, high = at + 1;
        while (low > begin && cells_[low - 1] == was) --low;
        while (high < end && cells_[high] == was) ++high;
        changed += change(low, high - low, state);
        for (const bool above : {false, true}) {
            if (above ? row + 1 >= rows_ : row == 0) continue;
            for (std::size_t k = low; k < high; ++k) {
                const std::size_t other = above ? k + columns_ : k - columns_;
                if (cells_[other] == was && (k == low || cells_[other - 1] != was)) open.push_back(other);
            }
        }
    }
    return changed;
}

std::pair<std::size_t, std::size_t> GridMap::clear_speckles(std::size_t largest, std::uint8_t state) {
    const Step step(*this);
    memory::BitSet seen(cells_.size(), memory::Category::Scratch);
    std::vector<std::size_t> group, small;
    std::size_t groups = 0;
    for (std::size_t start = 0; start < cells_.size(); ++start) {
        if (cells_[start] != kOccupied || seen.test(start)) continue;
        group.assign(1, start), seen.set(start);
        for (std::size_t next = 0; next < group.size(); ++next) {
            const auto row = static_cast<std::int64_t>(group[next] / columns_), column = static_cast<std::int64_t>(group[next] % columns_);
            for (std::int64_t r = row - 1; r <= row + 1; ++r)
                for (std::int64_t c = column - 1; c <= column + 1; ++c) {
                    if (!holds({r, c})) continue;
                    const std::size_t other = static_cast<std::size_t>(r) * columns_ + static_cast<std::size_t>(c);
                    if (cells_[other] == kOccupied && !seen.test(other)) seen.set(other), group.push_back(other);
                }
        }
        if (group.size() <= largest) ++groups, small.insert(small.end(), group.begin(), group.end());
    }
    for (const auto k : small) change(k, 1, state);
    return {small.size(), groups};
}

bool GridMap::trim() {
    std::size_t low = rows_, high = 0, left = columns_, right = 0;
    for (std::size_t r = 0; r < rows_; ++r)
        for (std::size_t c = 0; c < columns_; ++c)
            if (at(r, c) != kUnknown) low = std::min(low, r), high = std::max(high, r + 1), left = std::min(left, c), right = std::max(right, c + 1);
    if (low >= high || (!low && !left && high == rows_ && right == columns_)) return false;
    if (depth_) throw std::logic_error("trimming is a step of its own");
    const Step step(*this);
    const auto cut = [&](const memory::Buffer<std::uint8_t>& from) {
        memory::Buffer<std::uint8_t> out;
        if (from.empty()) return out;
        out = memory::Buffer<std::uint8_t>::uninitialized((high - low) * (right - left), memory::Category::Points);
        for (std::size_t r = low; r < high; ++r) std::copy_n(from.data() + r * columns_ + left, right - left, out.data() + (r - low) * (right - left));
        return out;
    };
    auto cells = cut(cells_), pixels = cut(pixels_);
    const double x = static_cast<double>(left) * resolution_, y = static_cast<double>(low) * resolution_, c = std::cos(origin_[2]), s = std::sin(origin_[2]);
    const std::array<double, 3> origin = {origin_[0] + c * x - s * y, origin_[1] + s * x + c * y, origin_[2]};
    open_.bytes += cells_.bytes() + pixels_.bytes();
    open_.whole = std::make_unique<Whole>(Whole{rows_, columns_, resolution_, origin_, true, std::move(cells_), std::move(pixels_), counts_});
    cells_ = std::move(cells), pixels_ = std::move(pixels), rows_ = high - low, columns_ = right - left, origin_ = origin;
    count_all();
    return true;
}

void GridMap::set_place(double resolution, std::array<double, 3> origin) {
    if (!(resolution > 0)) throw std::runtime_error("the map resolution must be greater than zero");
    if (resolution == resolution_ && origin == origin_) return;
    if (depth_) throw std::logic_error("moving the map is a step of its own");
    const Step step(*this);
    open_.whole = std::make_unique<Whole>(Whole{rows_, columns_, resolution_, origin_, false, {}, {}, counts_});
    resolution_ = resolution, origin_ = origin;
}

void GridMap::close_step() {
    if (--depth_ || (open_.runs.empty() && !open_.whole)) return;
    for (const auto& record : redo_) undo_bytes_ -= record.bytes;
    redo_.clear();
    Record record = std::exchange(open_, {});
    record.runs.shrink_to_fit();
    if (!record.whole) record.bytes = record.runs.size() * sizeof(Run), record.booked = memory::Booking(memory::Category::Undo, record.bytes);  // a whole map is booked by its buffers
    record.state = std::exchange(state_, ++states_);
    undo_bytes_ += record.bytes;
    undo_.push_back(std::move(record));
    while (undo_bytes_ > undo_limit_ && undo_.size() > 1) undo_bytes_ -= undo_.front().bytes, undo_.pop_front();
}

bool GridMap::swap_step(std::deque<Record>& from, std::deque<Record>& to) {
    if (depth_ || from.empty()) return false;
    Record record = std::move(from.back());
    from.pop_back();
    if (record.whole) {
        Whole& other = *record.whole;
        std::swap(other.rows, rows_), std::swap(other.columns, columns_), std::swap(other.resolution, resolution_), std::swap(other.origin, origin_), std::swap(other.counts, counts_);
        if (other.with_cells) {
            const std::size_t before = other.cells.bytes() + other.pixels.bytes();
            std::swap(other.cells, cells_), std::swap(other.pixels, pixels_);
            undo_bytes_ += other.cells.bytes() + other.pixels.bytes() - before, record.bytes = other.cells.bytes() + other.pixels.bytes();
        }
    } else {  // backwards, so that a cell painted twice in one stroke ends as it began
        std::vector<Run> back;
        for (auto run = record.runs.rbegin(); run != record.runs.rend(); ++run)
            for (std::size_t k = run->from; k < std::size_t{run->from} + run->count; ++k) {
                const std::uint8_t now = cells_[k];
                if (!back.empty() && back.back().was == now && std::size_t{back.back().from} + back.back().count == k) ++back.back().count;
                else back.push_back({static_cast<std::uint32_t>(k), 1, now});
                --counts_[now], ++counts_[run->was], cells_[k] = run->was;
            }
        undo_bytes_ += back.size() * sizeof(Run) - record.bytes;
        record.runs = std::move(back), record.bytes = record.runs.size() * sizeof(Run);
        record.booked = memory::Booking(memory::Category::Undo, record.bytes);
    }
    std::swap(record.state, state_);
    to.push_back(std::move(record));
    return true;
}

// ---- saving

GreyImage GridMap::image() const {
    const auto meaning = meanings(mode_, negate_, occupied_above_, free_below_);
    const auto shade = shades(mode_, negate_, occupied_above_, free_below_);
    GreyImage out{columns_, rows_, memory::Buffer<std::uint8_t>::uninitialized(cells_.size(), memory::Category::Scratch)};
    for (std::size_t r = 0; r < rows_; ++r)
        for (std::size_t c = 0; c < columns_; ++c) {
            const std::size_t k = r * columns_ + c;
            out.pixels[(rows_ - 1 - r) * columns_ + c] = !pixels_.empty() && meaning[pixels_[k]] == cells_[k] ? pixels_[k] : shade[cells_[k]];
        }
    return out;
}

GreyImage GridMap::write_files(const fs::path& path) const {
    const fs::path image_path = described(path) ? fs::path(path).replace_extension(".pgm") : path;
    const fs::path text_path = described(path) ? path : fs::path(path).replace_extension(".yaml");
    auto picture = image();
    const bool pgm = lower(image_path.extension().string()) == ".pgm";
    if (!pgm && !write_picture_) throw std::runtime_error("cannot write image: " + image_path.string());
    // Both are written under other names first: a failed save leaves the pair as it was.
    const fs::path image_part = io::partial(image_path), text_part = io::partial(text_path);
    try {
        if (pgm) {
            std::ofstream out(image_part, std::ios::binary | std::ios::trunc);
            out << "P5\n# written by MapBarber\n" << columns_ << ' ' << rows_ << "\n255\n";
            out.write(reinterpret_cast<const char*>(picture.pixels.data()), static_cast<std::streamsize>(picture.pixels.size()));
            if (!out.flush()) throw std::runtime_error("cannot write " + image_path.string());
        } else {
            write_picture_(image_part, lower(image_path.extension().string()).substr(1), picture);
        }
        std::ofstream out(text_part, std::ios::binary | std::ios::trunc);
        out << "image: " << image_path.filename().string() << "\nmode: " << mode_ << "\nresolution: " << number_text(resolution_) << "\norigin: [" << number_text(origin_[0]) << ", "
            << number_text(origin_[1]) << ", " << number_text(origin_[2]) << "]\nnegate: " << (negate_ ? 1 : 0) << "\noccupied_thresh: " << occupied_text_ << "\nfree_thresh: " << free_text_ << "\n";
        if (!out.flush()) throw std::runtime_error("cannot write " + text_path.string());
        out.close();
        fs::rename(image_part, image_path);
        fs::rename(text_part, text_path);
    } catch (...) {
        std::error_code ignored;
        fs::remove(image_part, ignored), fs::remove(text_part, ignored);
        throw;
    }
    return picture;
}

void GridMap::write_copy(const fs::path& path) const { write_files(path); }

void GridMap::take(const GridMap& other) {
    if (depth_) throw std::logic_error("taking over a map is a step of its own");
    const Step step(*this);
    open_.bytes += cells_.bytes() + pixels_.bytes();
    open_.whole = std::make_unique<Whole>(Whole{rows_, columns_, resolution_, origin_, true, std::move(cells_), std::move(pixels_), counts_});
    const auto copy = [](const memory::Buffer<std::uint8_t>& from) {
        auto out = memory::Buffer<std::uint8_t>::uninitialized(from.size(), memory::Category::Points);
        std::copy(from.begin(), from.end(), out.begin());
        return out;
    };
    cells_ = copy(other.cells_), pixels_ = other.pixels_.empty() ? memory::Buffer<std::uint8_t>() : copy(other.pixels_);
    rows_ = other.rows_, columns_ = other.columns_, resolution_ = other.resolution_, origin_ = other.origin_;
    count_all();
}

void GridMap::save(const fs::path& path) {
    const auto picture = write_files(path);
    pixels_ = memory::Buffer<std::uint8_t>::uninitialized(cells_.size(), memory::Category::Points);
    for (std::size_t r = 0; r < rows_; ++r) std::copy_n(picture.pixels.data() + (rows_ - 1 - r) * columns_, columns_, pixels_.data() + r * columns_);
    path_ = path, saved_ = state_;
}

}  // namespace mapbarber::maps
