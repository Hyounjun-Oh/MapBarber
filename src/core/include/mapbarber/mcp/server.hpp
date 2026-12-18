// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The Model Context Protocol (MCP) as far as tools need it: JSON-RPC 2.0, one message a line. No transport here -
// lines come in through receive() and go out through `send` - so the same code serves the program that talks over
// standard input and output and the window that talks over a socket.
//
// Handled: initialize (protocol versions 2024-11-05 to 2025-06-18), ping, tools/list, tools/call with progress
// notifications. Nothing else is offered: no resources, no prompts, no sampling, and no request is ever sent to the
// other side. Messages have a largest size and depth; whatever arrives, a well-formed answer goes back or none at all.
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mapbarber::mcp {

struct Tool {
    std::string name, description;
    nlohmann::ordered_json input_schema;
    bool read_only = true;     // changes nothing, in memory or on disk
    bool destructive = false;  // may write over what is on disk
};

using Progress = std::function<void(double done, double total)>;  // total 0: not known

std::string base64(std::string_view bytes);

struct Host {
    std::string version;       // of the program
    std::string instructions;  // for the model that uses the tools
    std::function<std::vector<Tool>()> tools;
    bool tools_change = false;  // the tools may become others while connected (Server::tools_changed tells)
    // Runs a tool and gives its answer ({"ok": …}, as session::Commands answers); nullopt: there is no such tool.
    std::function<std::optional<nlohmann::ordered_json>(const std::string& tool, const nlohmann::ordered_json& arguments, const Progress& progress)> call;
    // The picture that belongs to the answer of the call just made: a PNG file as base64 text; empty: none. May be unset.
    std::function<std::string()> picture;
};

class Server {
public:
    static constexpr std::size_t kLargestMessage = 256 * 1024;
    static constexpr int kDeepest = 32;
    static constexpr std::size_t kLargestBatch = 16;

    Server(Host host, std::function<void(const std::string& line)> send);
    void receive(std::string_view line) noexcept;  // one message; answers go out through `send`
    bool ready() const noexcept { return ready_; }  // the other side has said who it is
    // Tells the other side that the tools are others now, when it is listening and the host said they may change.
    void tools_changed();

private:
    using json = nlohmann::ordered_json;
    std::optional<json> handle(const json& message);  // the answer to one message, if it wants one
    json call_tool(const json& params);
    void say(const json& message);

    Host host_;
    std::function<void(const std::string&)> send_;
    bool ready_ = false;
    std::string version_;  // of the protocol, as agreed
};

}  // namespace mapbarber::mcp
