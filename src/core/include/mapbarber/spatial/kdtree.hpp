// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// A k-d tree over 3D points (nanoflann), standing in for scipy's cKDTree. It keeps a view of the points, so they
// must outlive it; its own memory (index and nodes) is booked under memory::Category::Index.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "mapbarber/memory/booking.hpp"

namespace mapbarber::spatial {

class KdTree {
public:
    // `xyz` holds x y z of each point in turn (3 doubles a point).
    explicit KdTree(std::span<const double> xyz);
    ~KdTree();
    KdTree(KdTree&&) noexcept;
    KdTree& operator=(KdTree&&) noexcept;

    std::size_t size() const noexcept { return xyz_.size() / 3; }

    // The k nearest points to `query`, nearest first: indices and Euclidean distances. Fewer when the tree is
    // smaller. With `upper_bound`, only points closer than it (cKDTree's distance_upper_bound).
    std::size_t nearest(const double* query, std::size_t k, std::uint32_t* index, double* distance,
                        double upper_bound = -1.0) const;
    // Points within `radius` of `query`, the boundary included (cKDTree.query_ball_point).
    std::vector<std::uint32_t> within(const double* query, double radius) const;
    std::size_t count_within(const double* query, double radius) const;

private:
    struct Impl;
    std::span<const double> xyz_;
    std::unique_ptr<Impl> impl_;
    memory::Booking booking_;
};

}  // namespace mapbarber::spatial
