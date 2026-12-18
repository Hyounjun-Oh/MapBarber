// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/spatial/kdtree.hpp"

#include <nanoflann.hpp>

#include <algorithm>
#include <cmath>

namespace mapbarber::spatial {

namespace {
struct Cloud {
    std::span<const double> xyz;
    std::size_t kdtree_get_point_count() const { return xyz.size() / 3; }
    double kdtree_get_pt(std::size_t index, std::size_t dim) const { return xyz[3 * index + dim]; }
    template <class Box>
    bool kdtree_get_bbox(Box&) const { return false; }
};
using Index = nanoflann::KDTreeSingleIndexAdaptor<nanoflann::L2_Simple_Adaptor<double, Cloud, double, std::uint32_t>, Cloud, 3, std::uint32_t>;
constexpr std::size_t kLeaf = 10;
}  // namespace

struct KdTree::Impl {
    Cloud cloud;
    Index index;
    explicit Impl(std::span<const double> xyz)
        : cloud{xyz}, index(3, cloud, nanoflann::KDTreeSingleIndexAdaptorParams(kLeaf)) {}
};

KdTree::KdTree(std::span<const double> xyz)
    // an index entry a point, and about two tree nodes per leaf of kLeaf points
    : xyz_(xyz), booking_(memory::Category::Index, xyz.size() / 3 * 4 + xyz.size() / 3 / kLeaf * 2 * 64) {
    impl_ = std::make_unique<Impl>(xyz);
}

KdTree::~KdTree() = default;
KdTree::KdTree(KdTree&&) noexcept = default;
KdTree& KdTree::operator=(KdTree&&) noexcept = default;

std::size_t KdTree::nearest(const double* query, std::size_t k, std::uint32_t* index, double* distance, double upper_bound) const {
    k = std::min(k, size());
    if (k == 0) return 0;
    constexpr std::size_t kFew = 32;  // the usual small k needs no heap
    std::uint32_t few_found[kFew];
    double few_squared[kFew];
    std::vector<std::uint32_t> many_found(k > kFew ? k : 0);
    std::vector<double> many_squared(k > kFew ? k : 0);
    std::uint32_t* found = k > kFew ? many_found.data() : few_found;
    double* squared = k > kFew ? many_squared.data() : few_squared;
    const std::size_t got = upper_bound >= 0 ? impl_->index.rknnSearch(query, k, found, squared, upper_bound * upper_bound)
                                             : impl_->index.knnSearch(query, k, found, squared);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < got; ++i) {
        const double d = std::sqrt(squared[i]);
        if (upper_bound >= 0 && !(d < upper_bound)) break;
        index[kept] = found[i];
        distance[kept] = d;
        ++kept;
    }
    return kept;
}

std::vector<std::uint32_t> KdTree::within(const double* query, double radius) const {
    std::vector<nanoflann::ResultItem<std::uint32_t, double>> matches;
    const double limit = radius * radius;
    impl_->index.radiusSearch(query, limit * (1.0 + 1e-12) + 1e-300, matches, nanoflann::SearchParameters(0.0f, false));
    std::vector<std::uint32_t> out;
    out.reserve(matches.size());
    for (const auto& match : matches)
        if (match.second <= limit) out.push_back(match.first);
    std::sort(out.begin(), out.end());
    return out;
}

std::size_t KdTree::count_within(const double* query, double radius) const { return within(query, radius).size(); }

}  // namespace mapbarber::spatial
