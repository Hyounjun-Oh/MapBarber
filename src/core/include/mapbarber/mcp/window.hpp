// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The MCP program speaking for a MapBarber window (mapbarber --mcp): the tools are run by the window, on the document
// the user has in front, and the user sees every change and can take it back. This is the program's side of the line
// (mcp/local.hpp); the window's side is app/mcp_link.
//
// Over the line, one JSON text a line. The window speaks first, as soon as a program is let in:
//   {"hello": 1, "program": "mapbarber", "version": "…", "edits": …, "pictures": …, "writes": …, "control": …,   (true or false each)
//    "tools": [{"name", "description", "input_schema", "changes", "writes"}, …]}     (what the window offers, as its own build says)
// or, when it serves another program already (one at a time), {"ok": false, "error": {"code": "busy", …}}, and lets
// go. Then, as often as the program likes:
//   {"tool": "…", "arguments": {…}}       ->  any number of {"progress": [done, total]}, a {"picture": "<PNG as base64>"}
//                                             when the answer has one, then the answer {"ok": …}
#pragma once

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mapbarber/mcp/local.hpp"
#include "mapbarber/mcp/server.hpp"
#include "mapbarber/session/commands.hpp"

namespace mapbarber::mcp {

// What a window says of itself.
nlohmann::ordered_json hello(const std::string& version, const session::CommandOptions& allowed);
// Every tool a window can offer, whatever it allows: what is listed while no window can be reached.
std::vector<session::CommandTool> all_window_tools();

class WindowClient {
public:
    // `pid`: the window to speak for, when several listen. `folder`: where windows listen (default: socket_folder()).
    explicit WindowClient(std::string version, std::optional<long> pid = std::nullopt, std::optional<std::filesystem::path> folder = std::nullopt);

    // The tools the window offers now, as it says itself; every tool a window can offer while none can be reached
    // (a call the window does not allow is then refused with what to do about it).
    std::vector<session::CommandTool> tools();
    const std::vector<session::CommandTool>& window_tools() const noexcept { return window_tools_; }  // without telling anyone
    // Runs a tool in the window. Never throws; {"ok": false, "error": {"code": "no_window", …}} when none can be reached.
    nlohmann::ordered_json call(const std::string& tool, const nlohmann::ordered_json& arguments, const std::function<void(std::size_t done, std::size_t total)>& progress) noexcept;
    // The window now allows other things than when tools() was last asked.
    bool changed() const noexcept { return told_ != listed_; }
    // The picture that came with the answer of the call just made (a PNG as base64), given once; empty: none.
    std::string take_picture() noexcept { return std::exchange(picture_, {}); }
    bool connected() const noexcept { return link_.open(); }
    const std::string& why() const noexcept { return why_; }  // no window could be reached, the last time

private:
    bool reach() noexcept;
    std::string version_;
    std::optional<long> pid_;
    std::optional<std::filesystem::path> folder_;
    Connection link_;
    std::vector<session::CommandTool> window_tools_;  // as the window listed them; empty: none reached yet
    std::string told_, listed_;                       // what the window listed, and what was passed on, as text
    std::string picture_;
    std::string why_;
};

// `client` must outlive the host.
Host host_of(WindowClient& client, std::string version);

}  // namespace mapbarber::mcp
