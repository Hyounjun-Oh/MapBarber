// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/mcp/server.hpp"

#include <algorithm>
#include <stdexcept>

namespace mapbarber::mcp {

using json = nlohmann::ordered_json;

namespace {

constexpr const char* kVersions[] = {"2025-06-18", "2025-03-26", "2024-11-05"};  // newest first

// A problem with the message itself, answered as a JSON-RPC error.
struct Fault {
    int code;
    std::string message;
};
enum : int { kParseError = -32700, kInvalidRequest = -32600, kNoMethod = -32601, kInvalidParams = -32602, kInternal = -32603 };

json fault(const json& id, const Fault& f) { return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", f.code}, {"message", f.message}}}}; }

bool is_id(const json& id) { return id.is_string() || id.is_number_integer(); }

}  // namespace

std::string base64(std::string_view bytes) {
    static constexpr char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t k = 0; k < bytes.size(); k += 3) {
        const std::size_t left = bytes.size() - k;
        const std::uint32_t three = (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[k])) << 16) |
                                    (left > 1 ? static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[k + 1])) << 8 : 0u) |
                                    (left > 2 ? static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[k + 2])) : 0u);
        out += kLetters[(three >> 18) & 63], out += kLetters[(three >> 12) & 63];
        out += left > 1 ? kLetters[(three >> 6) & 63] : '=', out += left > 2 ? kLetters[three & 63] : '=';
    }
    return out;
}

Server::Server(Host host, std::function<void(const std::string&)> send) : host_(std::move(host)), send_(std::move(send)) {}

void Server::say(const json& message) { send_(message.dump(-1, ' ', false, json::error_handler_t::replace)); }

void Server::tools_changed() {
    if (ready_ && host_.tools_change) say({{"jsonrpc", "2.0"}, {"method", "notifications/tools/list_changed"}});
}

void Server::receive(std::string_view line) noexcept {
    try {
        if (line.find_first_not_of(" \t\r\n") == std::string_view::npos) return;  // an empty line between messages
        if (line.size() > kLargestMessage) return say(fault(nullptr, {kInvalidRequest, "the message is larger than " + std::to_string(kLargestMessage) + " bytes"}));
        bool deep = false;
        const json message = json::parse(line, [&](int depth, json::parse_event_t, json&) { return !(deep = deep || depth > kDeepest); }, false);
        if (deep) return say(fault(nullptr, {kInvalidRequest, "the message is nested too deeply"}));
        if (message.is_discarded()) return say(fault(nullptr, {kParseError, "Parse error"}));
        if (message.is_array()) {  // several at once (protocol 2025-03-26)
            if (message.empty() || message.size() > kLargestBatch) return say(fault(nullptr, {kInvalidRequest, "a batch holds 1 to " + std::to_string(kLargestBatch) + " messages"}));
            json answers = json::array();
            for (const auto& one : message)
                if (auto answer = handle(one)) answers.push_back(std::move(*answer));
            if (!answers.empty()) say(answers);
            return;
        }
        if (auto answer = handle(message)) say(*answer);
    } catch (...) {
        try {
            say(fault(nullptr, {kInternal, "Internal error"}));
        } catch (...) {
        }
    }
}

std::optional<json> Server::handle(const json& message) {
    if (!message.is_object()) return fault(nullptr, {kInvalidRequest, "a message must be a JSON object"});
    const bool asks = message.contains("id");  // a request wants an answer, a notification does not
    const json id = asks ? message["id"] : json(nullptr);
    try {
        if (asks && !is_id(id)) throw Fault{kInvalidRequest, "\"id\" must be a text or a whole number"};
        if (!message.contains("method")) {
            if (message.contains("result") || message.contains("error")) return std::nullopt;  // an answer to something never asked
            return fault(id, {kInvalidRequest, "a message needs a \"method\""});              // neither request nor notification: said even without an id
        }
        if (message.value("jsonrpc", json()) != "2.0" || !message["method"].is_string()) throw Fault{kInvalidRequest, "this is not a JSON-RPC 2.0 message"};
        const std::string method = message["method"].get<std::string>();
        const json none = json::object();
        const json& params = message.contains("params") ? message["params"] : none;
        if (!params.is_object()) throw Fault{kInvalidParams, "\"params\" must be an object"};
        if (!asks) {
            if (method == "notifications/initialized" && !version_.empty()) ready_ = true;
            return std::nullopt;  // cancelled, progress and what else may be told: nothing to do about it
        }
        json result;
        if (method == "initialize") {
            if (!params.contains("protocolVersion") || !params["protocolVersion"].is_string()) throw Fault{kInvalidParams, "\"protocolVersion\" is missing"};
            const std::string asked = params["protocolVersion"].get<std::string>();
            version_ = std::find(std::begin(kVersions), std::end(kVersions), asked) != std::end(kVersions) ? asked : kVersions[0];
            ready_ = false;
            result = {{"protocolVersion", version_},
                      {"capabilities", {{"tools", {{"listChanged", host_.tools_change}}}}},
                      {"serverInfo", {{"name", "mapbarber"}, {"title", "MapBarber"}, {"version", host_.version}}},
                      {"instructions", host_.instructions}};
        } else if (method == "ping") {
            result = json::object();
        } else if (version_.empty()) {
            throw Fault{kInvalidRequest, "\"initialize\" comes first"};
        } else if (method == "tools/list") {
            json tools = json::array();
            for (const auto& tool : host_.tools())
                tools.push_back({{"name", tool.name},
                                 {"description", tool.description},
                                 {"inputSchema", tool.input_schema},
                                 {"annotations", {{"readOnlyHint", tool.read_only}, {"destructiveHint", tool.destructive}, {"idempotentHint", tool.read_only}, {"openWorldHint", false}}}});
            result = {{"tools", std::move(tools)}};
        } else if (method == "tools/call") {
            result = call_tool(params);
        } else {
            throw Fault{kNoMethod, "Method not found"};
        }
        return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
    } catch (const Fault& f) {
        if (!asks) return std::nullopt;
        return fault(id, f);
    } catch (const std::exception&) {
        if (!asks) return std::nullopt;
        return fault(id, {kInternal, "Internal error"});
    }
}

json Server::call_tool(const json& params) {
    if (!params.contains("name") || !params["name"].is_string() || params["name"].get_ref<const std::string&>().size() > 64) throw Fault{kInvalidParams, "\"name\" must be the name of a tool"};
    const json none = json::object();
    const json& arguments = params.contains("arguments") ? params["arguments"] : none;
    if (!arguments.is_object()) throw Fault{kInvalidParams, "\"arguments\" must be an object"};
    // Progress is told only to those who asked for it, never backwards, and not more often than a few times a second.
    json token;
    if (params.contains("_meta") && params["_meta"].is_object() && params["_meta"].contains("progressToken") && is_id(params["_meta"]["progressToken"])) token = params["_meta"]["progressToken"];
    double told = -1;
    auto last = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const Progress progress = [&](double done, double total) {
        const auto now = std::chrono::steady_clock::now();
        if (token.is_null() || !(done > told) || now - last < std::chrono::milliseconds(250)) return;
        told = done, last = now;
        json note = {{"progressToken", token}, {"progress", done}};
        if (total > 0) note["total"] = total;
        say({{"jsonrpc", "2.0"}, {"method", "notifications/progress"}, {"params", std::move(note)}});
    };
    const auto answer = host_.call(params["name"].get<std::string>(), arguments, progress);
    if (!answer) throw Fault{kInvalidParams, "Unknown tool"};
    json content = json::array({{{"type", "text"}, {"text", answer->dump(-1, ' ', false, json::error_handler_t::replace)}}});
    if (std::string picture = host_.picture ? host_.picture() : std::string(); !picture.empty() && answer->value("ok", false))
        content.push_back({{"type", "image"}, {"data", std::move(picture)}, {"mimeType", "image/png"}});
    return {{"content", std::move(content)}, {"isError", !answer->value("ok", false)}};
}

}  // namespace mapbarber::mcp
