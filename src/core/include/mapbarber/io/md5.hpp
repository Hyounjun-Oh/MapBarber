// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// MD5 (RFC 1321) as a lowercase hex string — hashlib.md5(text).hexdigest(), which nuScenes uses for tokens.
#pragma once

#include <string>
#include <string_view>

namespace mapbarber::io {

std::string md5_hex(std::string_view data);

}  // namespace mapbarber::io
