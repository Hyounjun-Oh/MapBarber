// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mapbarber/mcp/window.hpp"

#include <algorithm>

#include "mapbarber/mcp/host.hpp"

namespace mapbarber::mcp {

using json = nlohmann::ordered_json;

namespace {
constexpr const char* kAllowances[] = {"edits", "pictures", "writes", "control"};
json failure(const char* code, const std::string& message) { return {{"ok", false}, {"error", {{"code", code}, {"message", message}}}}; }
}  // namespace

json hello(const std::string& version, const session::CommandOptions& allowed) {
    session::CommandOptions options = allowed;
    options.window = true;
    json tools = json::array();
    for (const auto& tool : session::Commands::tools_of({}, options))
        tools.push_back({{"name", tool.name}, {"description", tool.description}, {"input_schema", tool.input_schema}, {"changes", tool.changes}, {"writes", tool.writes}});
    return {{"hello", 1},          {"program", "mapbarber"},   {"version", version},          {"edits", allowed.edits},
            {"pictures", allowed.pictures}, {"writes", allowed.writes}, {"control", allowed.control}, {"tools", std::move(tools)}};
}

std::vector<session::CommandTool> all_window_tools() {
    session::CommandOptions all{.edits = true, .writes = true, .pictures = true, .window = true, .control = true};
    all.eval_folder = "/";  // so that `snapshot` is listed too
    return session::Commands::tools_of({}, all);
}

WindowClient::WindowClient(std::string version, std::optional<long> pid, std::optional<std::filesystem::path> folder)
    : version_(std::move(version)), pid_(pid), folder_(std::move(folder)) {}

bool WindowClient::reach() noexcept {
    if (link_.open()) return true;
    try {
        const std::filesystem::path folder = folder_ ? *folder_ : socket_folder();
        std::vector<std::filesystem::path> found;
        if (pid_) found = {socket_of(folder, *pid_)};
        else found = listening(folder);
        if (found.empty()) return why_ = "no MapBarber window is running with --mcp: ask the user to start one (mapbarber --mcp) and to open a document in it", false;
        if (found.size() > 1)
            return why_ = "several MapBarber windows are running with --mcp: the user must close all but one, or start this server for one of them (--window PID)", false;
        link_ = connect(found.front());
        if (!link_.open()) return why_ = "the MapBarber window with that process number is not running with --mcp", false;
        const std::optional<std::string> line = link_.line(5000);  // the window speaks first
        const json answer = line ? json::parse(*line, nullptr, false) : json();
        if (answer.is_object() && answer.contains("error") && answer["error"].is_object() && answer["error"].value("code", json()) == "busy") {
            link_.close();
            return why_ = "the MapBarber window is already serving another program: only one at a time", false;
        }
        const bool known = answer.is_object() && answer.value("program", json()) == "mapbarber" && answer.contains("version") && answer["version"].is_string() &&
                           std::all_of(std::begin(kAllowances), std::end(kAllowances), [&](const char* key) { return answer.contains(key) && answer[key].is_boolean(); }) &&
                           answer.contains("tools") && answer["tools"].is_array();
        if (!known) {
            link_.close();
            return why_ = "what listens there did not answer as a MapBarber window does", false;
        }
        if (answer["version"].get<std::string>() != version_) {
            link_.close();
            return why_ = "the MapBarber window is of another version than this server: both must come from the same build", false;
        }
        std::vector<session::CommandTool> listed;  // the window's own words for its tools: the same build or not, they are what it runs
        for (const auto& tool : answer["tools"]) {
            if (!tool.is_object() || !tool.contains("name") || !tool["name"].is_string() || !tool.contains("description") || !tool["description"].is_string() ||
                !tool.contains("input_schema") || !tool["input_schema"].is_object() || listed.size() >= 64)
                continue;
            listed.push_back({tool["name"].get<std::string>(), tool["description"].get<std::string>(), tool["input_schema"], tool.value("changes", true), tool.value("writes", false)});
        }
        if (listed.empty()) {
            link_.close();
            return why_ = "the MapBarber window listed no tools", false;
        }
        window_tools_ = std::move(listed), told_ = answer["tools"].dump();
        why_.clear();
        return true;
    } catch (const std::exception& problem) {
        link_.close();
        why_ = std::string("the MapBarber window cannot be reached: ") + problem.what();
        return false;
    }
}

std::vector<session::CommandTool> WindowClient::tools() {
    reach();
    listed_ = told_;
    return window_tools_.empty() ? all_window_tools() : window_tools_;
}

json WindowClient::call(const std::string& tool, const json& arguments, const std::function<void(std::size_t, std::size_t)>& progress) noexcept {
    picture_.clear();
    try {
        if (!reach()) return failure("no_window", why_);
        if (!link_.send(json{{"tool", tool}, {"arguments", arguments}}.dump(-1, ' ', false, json::error_handler_t::replace)))
            return why_ = "the MapBarber window was closed", failure("no_window", "the MapBarber window was closed: ask the user to start it again (mapbarber --mcp)");
        for (;;) {
            const auto line = link_.line(-1);
            if (!line) return failure("no_window", "the MapBarber window was closed before it answered; what it had done until then is not known");
            const json answer = json::parse(*line, nullptr, false);
            if (answer.is_object() && answer.contains("progress")) {
                const json& at = answer["progress"];
                if (progress && at.is_array() && at.size() == 2 && at[0].is_number_unsigned() && at[1].is_number_unsigned()) progress(at[0].get<std::size_t>(), at[1].get<std::size_t>());
                continue;
            }
            if (answer.is_object() && answer.contains("picture")) {
                if (answer["picture"].is_string()) picture_ = answer["picture"].get<std::string>();
                continue;
            }
            if (answer.is_object() && answer.contains("ok") && answer["ok"].is_boolean()) {
                if (!answer["ok"].get<bool>() && answer.contains("error") && answer["error"].is_object() && answer["error"].value("code", "") == "unknown_tool")
                    return failure("not_allowed", "the MapBarber window does not offer `" + tool +
                                                      "` as it was started: the user starts it with --mcp-full (or --mcp-edits, --mcp-pictures, --mcp-writes, --mcp-control, "
                                                      "--mcp-eval-dir) to allow more");
                return answer;
            }
            link_.close();
            return failure("failed", "the MapBarber window answered with something that is no answer");
        }
    } catch (...) {
        link_.close();
        return failure("failed", "the call could not be passed to the MapBarber window");
    }
}

Host host_of(WindowClient& client, std::string version) {
    Host host;
    host.version = std::move(version);
    host.instructions = std::string(kInstructions) +
                        " This server speaks for the user's MapBarber window: the tools work on the document the user has in front there, the user sees every "
                        "change and can take it back with Ctrl+Z. Start with `info`; documents are opened and saved by the user, in the window.";
    host.tools_change = true;
    host.tools = [&client] {
        std::vector<Tool> out;
        for (const auto& tool : client.tools()) out.push_back({tool.name, tool.description, tool.input_schema, !tool.changes && !tool.writes, tool.writes});
        return out;
    };
    host.call = [&client](const std::string& tool, const json& arguments, const Progress& progress) -> std::optional<json> {
        const auto& offered = client.window_tools();  // the window itself says what it allows
        const auto all = all_window_tools();
        const auto has = [&](const std::vector<session::CommandTool>& some) { return std::any_of(some.begin(), some.end(), [&](const session::CommandTool& one) { return one.name == tool; }); };
        if (!has(offered) && !has(all)) return std::nullopt;
        return client.call(tool, arguments, [&progress](std::size_t done, std::size_t total) { progress(static_cast<double>(done), static_cast<double>(total)); });
    };
    host.picture = [&client] { return client.take_picture(); };
    return host;
}

}  // namespace mapbarber::mcp
