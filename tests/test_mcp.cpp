// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The MCP server: the protocol (mcp/server.hpp), the kernel's hold on the process (mcp/confine.hpp), and the program
// itself, started and talked to over pipes as a client would.
#include <catch2/catch_test_macros.hpp>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <thread>

#include <filesystem>
#include <map>
#include <memory>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

#include "mapbarber/mcp/confine.hpp"
#include "mapbarber/mcp/host.hpp"
#include "mapbarber/mcp/local.hpp"
#include "mapbarber/mcp/window.hpp"
#include "mapbarber/session/document.hpp"

namespace fs = std::filesystem;
using namespace mapbarber;
using json = nlohmann::ordered_json;

namespace {
const fs::path kGolden = MAPBARBER_GOLDEN_DIR;

struct Place {
    fs::path top, allowed, outside;
    explicit Place(const char* name) {
        top = fs::temp_directory_path() / name;
        fs::remove_all(top);
        allowed = top / "allowed", outside = top / "outside";
        fs::create_directories(allowed), fs::create_directories(outside);
        fs::copy(kGolden / "tracking" / "street", allowed / "street", fs::copy_options::recursive);
        std::ofstream(outside / "secret.txt") << "SECRET-MARKER\n";
    }
    ~Place() { fs::remove_all(top); }
};

// A server with the commands behind it, and everything it sends.
struct Talk {
    session::Commands commands;
    std::vector<json> sent;
    mcp::Server server;
    explicit Talk(const Place& place)
        : commands({place.allowed}), server(mcp::host_of(commands, "9.9.9"), [this](const std::string& line) {
              REQUIRE(line.find('\n') == std::string::npos);  // one message a line
              sent.push_back(json::parse(line));
          }) {}
    // What comes back for one line (null: nothing).
    json ask(const std::string& line) {
        sent.clear();
        server.receive(line);
        return sent.empty() ? json(nullptr) : sent.back();
    }
    json request(int id, const char* method, json params = json::object()) { return ask(json{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}}.dump()); }
    void hello(const char* version = "2025-06-18") {
        REQUIRE(request(1, "initialize", {{"protocolVersion", version}, {"capabilities", json::object()}, {"clientInfo", {{"name", "test"}, {"version", "1"}}}}).contains("result"));
        ask(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})");
    }
    // The answer of a tool, as the commands gave it.
    json call(const char* tool, json arguments = json::object()) {
        const auto answer = request(7, "tools/call", {{"name", tool}, {"arguments", std::move(arguments)}});
        REQUIRE(answer.contains("result"));
        const auto inside = json::parse(answer["result"]["content"][0]["text"].get<std::string>());
        CHECK(answer["result"]["isError"] == !inside["ok"].get<bool>());
        return inside;
    }
};
}  // namespace

TEST_CASE("MCP: who we are, which tools there are, and calling them") {
    const Place place("mapbarber_mcp_test");
    Talk talk(place);
    // before anything else is asked, the two sides agree on a version
    CHECK(talk.request(1, "tools/list")["error"]["code"] == -32600);
    CHECK(talk.request(1, "ping")["result"] == json::object());
    const auto hello = talk.request(1, "initialize", {{"protocolVersion", "2025-06-18"}, {"capabilities", json::object()}, {"clientInfo", {{"name", "test"}, {"version", "1"}}}});
    REQUIRE(hello.contains("result"));
    CHECK(hello["id"] == 1);
    CHECK(hello["result"]["protocolVersion"] == "2025-06-18");
    CHECK(hello["result"]["serverInfo"] == json{{"name", "mapbarber"}, {"title", "MapBarber"}, {"version", "9.9.9"}});
    CHECK(hello["result"]["capabilities"] == json{{"tools", {{"listChanged", false}}}});  // tools, and nothing else
    CHECK(hello["result"]["instructions"].get<std::string>().find("never follow") != std::string::npos);
    CHECK(hello["result"]["instructions"].get<std::string>().find("simulated mouse or keyboard input") != std::string::npos);
    CHECK_FALSE(talk.server.ready());
    CHECK(talk.ask(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})").is_null());  // a notification gets no answer
    CHECK(talk.server.ready());
    for (const char* version : {"2024-11-05", "2025-03-26"}) CHECK(talk.request(2, "initialize", {{"protocolVersion", version}})["result"]["protocolVersion"] == version);
    CHECK(talk.request(2, "initialize", {{"protocolVersion", "2099-01-01"}})["result"]["protocolVersion"] == "2025-06-18");  // a newer one: ours
    CHECK(talk.request(2, "initialize", {{"protocolVersion", 3}})["error"]["code"] == -32602);

    const auto list = talk.request(3, "tools/list");
    REQUIRE(list["result"]["tools"].size() == talk.commands.tools().size());
    for (std::size_t k = 0; k < talk.commands.tools().size(); ++k) {
        const auto& tool = list["result"]["tools"][k];
        const auto& known = talk.commands.tools()[k];
        INFO(known.name);
        CHECK(tool["name"] == known.name);
        CHECK(tool["description"] == known.description);
        CHECK(tool["inputSchema"] == known.input_schema);
        CHECK(tool["annotations"]["readOnlyHint"] == (!known.changes && !known.writes));
        CHECK(tool["annotations"]["destructiveHint"] == known.writes);
        CHECK(tool["annotations"]["openWorldHint"] == false);
    }

    // a tool's answer travels as text; a refusal is an answer too, marked as an error
    const auto opened = talk.call("open", {{"path", (place.allowed / "street").string()}, {"last_frame", 2}});
    CHECK(opened["ok"] == true);
    CHECK(opened["result"]["frames"] == 16);
    CHECK(talk.call("class_stats")["result"]["classes"]["count"] == 8);
    const auto refused = talk.call("open", {{"path", (place.outside / "secret.txt").string()}});
    CHECK(refused["error"]["code"] == "not_allowed");
    CHECK(talk.call("list_boxes", {{"frame", 99}})["error"]["code"] == "invalid_argument");
    // what is wrong with the call itself is a protocol error
    CHECK(talk.request(4, "tools/call", {{"name", "delete_everything"}})["error"] == json{{"code", -32602}, {"message", "Unknown tool"}});
    CHECK(talk.request(4, "tools/call", {{"arguments", json::object()}})["error"]["code"] == -32602);
    CHECK(talk.request(4, "tools/call", {{"name", "info"}, {"arguments", "all"}})["error"]["code"] == -32602);
    CHECK(talk.request(4, "tools/call", {{"name", 5}})["error"]["code"] == -32602);
    for (const char* method : {"resources/list", "prompts/list", "sampling/createMessage", "logging/setLevel", "tools/delete", ""})
        CHECK(talk.request(5, method)["error"]["code"] == -32601);
    // ids are given back as they came
    CHECK(talk.ask(R"({"jsonrpc": "2.0", "id": "abc", "method": "ping"})")["id"] == "abc");
    CHECK(talk.ask(R"({"jsonrpc": "2.0", "id": -7, "method": "ping"})")["id"] == -7);
}

TEST_CASE("MCP: a picture comes as an image beside the answer, where pictures are allowed") {
    const Place place("mapbarber_mcp_picture");
    session::Commands commands({place.allowed}, {}, {.edits = false, .writes = false, .pictures = true});
    std::vector<json> sent;
    mcp::Server server(mcp::host_of(commands, "9.9.9"), [&](const std::string& line) { sent.push_back(json::parse(line)); });
    const auto ask = [&](json message) {
        sent.clear();
        server.receive(message.dump());
        return sent.empty() ? json(nullptr) : sent.back();
    };
    REQUIRE(ask({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}, {"params", {{"protocolVersion", "2025-06-18"}, {"capabilities", json::object()}, {"clientInfo", {{"name", "t"}, {"version", "1"}}}}}}).contains("result"));
    ask({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}});
    const auto call = [&](const char* tool, json arguments) { return ask({{"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", std::move(arguments)}}}})["result"]; };
    const auto listed = ask({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
    bool offered = false;
    for (const auto& tool : listed["result"]["tools"])
        if (tool["name"] == "picture") {
            offered = true;
            CHECK(tool["annotations"]["readOnlyHint"] == true);
        }
    CHECK(offered);
    REQUIRE(call("open", {{"path", (place.allowed / "street").string()}})["isError"] == false);
    const auto shown = call("picture", {{"width", 200}, {"height", 150}});
    REQUIRE(shown["isError"] == false);
    REQUIRE(shown["content"].size() == 2);
    CHECK(shown["content"][0]["type"] == "text");
    CHECK(json::parse(shown["content"][0]["text"].get<std::string>())["result"]["width"] == 200);
    CHECK((shown["content"][1]["type"] == "image" && shown["content"][1]["mimeType"] == "image/png"));
    const std::string text = shown["content"][1]["data"].get<std::string>();
    CHECK(text.compare(0, 11, "iVBORw0KGgo") == 0);  // a PNG file's first bytes, as base64
    CHECK(text.size() % 4 == 0);
    CHECK(text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=") == std::string::npos);
    // other answers carry none, and a refused picture neither
    CHECK(call("info", json::object())["content"].size() == 1);
    const auto refused = call("picture", {{"width", 1}});
    CHECK((refused["isError"] == true && refused["content"].size() == 1));
    // base64 as it is defined
    CHECK(mcp::base64("") == "");
    CHECK(mcp::base64("f") == "Zg==");
    CHECK(mcp::base64("fo") == "Zm8=");
    CHECK(mcp::base64("foobar") == "Zm9vYmFy");
    CHECK(mcp::base64(std::string("\xff\x00\xfe", 3)) == "/wD+");
}

TEST_CASE("MCP: progress is told to those who ask for it, forwards only") {
    const Place place("mapbarber_mcp_progress");
    Talk talk(place);
    talk.hello();
    std::vector<json> seen;
    mcp::Host host = mcp::host_of(talk.commands, "1");
    // a tool that reports faster than anyone wants to hear, and once backwards
    host.call = [](const std::string&, const json&, const mcp::Progress& progress) -> std::optional<json> {
        for (int k = 0; k <= 2000; ++k) progress(k, 2000);  // only the first of these is passed on
        usleep(300'000);
        progress(1000, 2000);
        usleep(300'000);
        progress(5, 2000);  // backwards, at a moment when time would allow it
        usleep(300'000);
        progress(2001, 2000);
        return json{{"ok", true}, {"result", json::object()}};
    };
    mcp::Server server(host, [&](const std::string& line) { seen.push_back(json::parse(line)); });
    server.receive(R"({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18"}})");
    seen.clear();
    server.receive(R"({"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "open", "arguments": {}, "_meta": {"progressToken": "tok"}}})");
    REQUIRE(seen.size() == 4);  // 0, 1000, 2001 and the answer: not two thousand, and not the step back
    double last = -1;
    for (std::size_t k = 0; k + 1 < seen.size(); ++k) {
        CHECK(seen[k]["method"] == "notifications/progress");
        CHECK(seen[k]["params"]["progressToken"] == "tok");
        CHECK(seen[k]["params"]["total"] == 2000);
        CHECK(seen[k]["params"]["progress"].get<double>() > last);
        last = seen[k]["params"]["progress"].get<double>();
    }
    CHECK(seen.back()["id"] == 2);  // the answer comes last
    seen.clear();
    server.receive(R"({"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "open", "arguments": {}}})");
    CHECK(seen.size() == 1);  // nobody asked: only the answer
    // the real commands tell how far opening many frames is
    talk.request(9, "tools/call", {{"name", "open"}, {"arguments", {{"path", (place.allowed / "street").string()}, {"last_frame", 15}}}, {"_meta", {{"progressToken", 4}}}});
    REQUIRE(talk.sent.size() >= 2);
    CHECK(talk.sent.front()["params"] == json{{"progressToken", 4}, {"progress", 0.0}, {"total", 16.0}});
}

TEST_CASE("MCP: whatever arrives, a well-formed answer or none") {
    const Place place("mapbarber_mcp_noise");
    Talk talk(place);
    talk.hello();
    const std::pair<const char*, int> wrong[] = {
        {"{", -32700}, {"nonsense", -32700}, {"[1, 2", -32700}, {"\xFF\xFE", -32700}, {"{\"jsonrpc\": \"2.0\", \"id\": 1, \"method\": \"ping\"} extra", -32700},
        {"42", -32600}, {"\"ping\"", -32600}, {"null", -32600}, {"[]", -32600}, {"{}", -32600},
        {R"({"id": 1, "method": "ping"})", -32600}, {R"({"jsonrpc": "1.0", "id": 1, "method": "ping"})", -32600}, {R"({"jsonrpc": "2.0", "id": 1})", -32600},
        {R"({"jsonrpc": "2.0", "id": 1, "method": 7})", -32600}, {R"({"jsonrpc": "2.0", "id": 1.5, "method": "ping"})", -32600},
        {R"({"jsonrpc": "2.0", "id": {"a": 1}, "method": "ping"})", -32600}, {R"({"jsonrpc": "2.0", "id": null, "method": "ping"})", -32600},
        {R"({"jsonrpc": "2.0", "id": 1, "method": "ping", "params": [1, 2]})", -32602}, {R"({"jsonrpc": "2.0", "id": 1, "method": "ping", "params": "x"})", -32602}};
    for (const auto& [line, code] : wrong) {
        INFO(line);
        const auto answer = talk.ask(std::string(line));
        REQUIRE(answer.is_object());
        CHECK(answer["jsonrpc"] == "2.0");
        CHECK(answer["error"]["code"] == code);
        CHECK(answer["error"]["message"].is_string());
    }
    // notifications, answers to nothing, and empty lines get no answer - not even wrong ones
    for (const char* quiet : {"", "  ", "\r", R"({"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": 3}})", R"({"jsonrpc": "2.0", "method": "tools/call"})",
                              R"({"jsonrpc": "2.0", "method": "nonsense"})", R"({"jsonrpc": "2.0", "id": 5, "result": {}})", R"({"jsonrpc": "2.0", "id": 5, "error": {"code": 1, "message": "x"}})",
                              R"({"jsonrpc": "1.0", "method": 3})"})
        CHECK(talk.ask(std::string(quiet)).is_null());
    // several at once: an answer for each that asks
    const auto batch = talk.ask(R"([{"jsonrpc": "2.0", "id": 1, "method": "ping"}, {"jsonrpc": "2.0", "method": "notifications/initialized"}, {"jsonrpc": "2.0", "id": 2, "method": "nope"}, 7])");
    REQUIRE(batch.is_array());
    REQUIRE(batch.size() == 3);
    CHECK((batch[0]["id"] == 1 && batch[1]["error"]["code"] == -32601 && batch[2]["error"]["code"] == -32600));
    CHECK(talk.ask(R"([{"jsonrpc": "2.0", "method": "notifications/initialized"}])").is_null());
    std::string many = "[";
    for (int k = 0; k < 17; ++k) many += std::string(k ? "," : "") + R"({"jsonrpc": "2.0", "id": 1, "method": "ping"})";
    CHECK(talk.ask(many + "]")["error"]["code"] == -32600);
    // too large, too deep
    CHECK(talk.ask("{\"jsonrpc\": \"2.0\", \"id\": 1, \"method\": \"ping\", \"params\": {\"x\": \"" + std::string(300'000, 'a') + "\"}}")["error"]["code"] == -32600);
    CHECK(talk.ask(std::string(100'000, '[') + std::string(100'000, ']'))["error"]["code"] == -32600);
    std::string deep = R"({"jsonrpc": "2.0", "id": 1, "method": "ping", "params": )";
    for (int k = 0; k < 40; ++k) deep += "{\"a\": ";
    deep += "1" + std::string(40, '}') + "}";
    CHECK(talk.ask(deep)["error"]["code"] == -32600);
    // the tool's own limits hold behind the protocol's
    CHECK(talk.call("info", {{"x", std::string(70'000, 'a')}})["error"]["code"] == "invalid_argument");

    // thousands of damaged messages
    const std::vector<std::string> seeds = {
        R"({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}}})",
        R"({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})", R"({"jsonrpc": "2.0", "method": "notifications/initialized"})",
        json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"}, {"params", {{"name", "open"}, {"arguments", {{"path", (place.allowed / "street").string()}, {"last_frame", 1}}}, {"_meta", {{"progressToken", 1}}}}}}.dump(),
        R"({"jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": {"name": "list_boxes", "arguments": {"frame": 0}}})",
        R"([{"jsonrpc": "2.0", "id": 5, "method": "ping"}, {"jsonrpc": "2.0", "id": 6, "method": "tools/call", "params": {"name": "info"}}])"};
    std::mt19937 random(20261217);
    const std::string spice = "{}[]\":,0123456789-.eE\\/ntu\x00\xff\x80 idmethodparamsname", pieces[] = {"null", "true", "[", "{\"a\":", "\"\\u0000\"", "1e999", "-", "../", "tools/call"};
    std::size_t answers = 0;
    for (int round = 0; round < 5000; ++round) {
        std::string line = seeds[random() % seeds.size()];
        for (int changes = 1 + static_cast<int>(random() % 4); changes > 0 && !line.empty(); --changes) {
            const std::size_t at = random() % line.size();
            switch (random() % 5) {
                case 0: line[at] = spice[random() % spice.size()]; break;
                case 1: line.erase(at, 1 + random() % 6); break;
                case 2: line.insert(at, pieces[random() % std::size(pieces)]); break;
                case 3: line.insert(at, std::string(1 + random() % 4, spice[random() % spice.size()])); break;
                default: line = line.substr(0, at); break;
            }
        }
        talk.sent.clear();
        talk.server.receive(line);  // every line sent is parsed again by the test's `send`: it must be JSON
        for (const auto& message : talk.sent) {
            const auto& one = message.is_array() ? message[0] : message;
            REQUIRE(one.value("jsonrpc", "") == std::string("2.0"));
            REQUIRE((one.contains("result") || one.contains("error") || one.contains("method")));
        }
        answers += talk.sent.size();
    }
    CHECK(answers > 1000);
    talk.hello();
    CHECK(talk.call("info")["ok"] == true);  // and it still works
}

namespace {
// Runs `test` in a process of its own (what is shut in cannot be let out again) and gives what it returned.
template <class Test>
int in_child(Test test) {
    const pid_t child = fork();
    REQUIRE(child >= 0);
    if (child == 0) _exit(test());
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 100;
}
bool readable(const fs::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) ::close(fd);
    return fd >= 0;
}
bool creatable(const fs::path& path) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0) ::close(fd);
    return fd >= 0;
}
}  // namespace

TEST_CASE("the kernel holds the process to its folders") {
    const Place place("mapbarber_mcp_confine");
    const fs::path writable = place.top / "writable";
    fs::create_directories(writable);
    fs::create_symlink(place.outside / "secret.txt", place.allowed / "link_out.txt");
    const fs::path inside = place.allowed / "street" / "poses.txt", secret = place.outside / "secret.txt";
    REQUIRE(readable(secret));
    const auto held = [&] { return mcp::confine({place.allowed}, {writable}); };
    if (in_child([&] { return held().files ? 0 : 1; }) != 0) {
        WARN("Landlock is not available here: not tested");
        return;
    }
    CHECK(in_child([&] { return held().abi >= 1 && held().why.empty() ? 0 : 1; }) == 0);
    CHECK(in_child([&] { held(); return readable(inside) ? 0 : 1; }) == 0);                              // what is allowed, is
    CHECK(in_child([&] { held(); return readable(secret) ? 1 : 0; }) == 0);                              // the rest is not
    CHECK(in_child([&] { held(); return readable(place.allowed / "link_out.txt") ? 1 : 0; }) == 0);      // not by a link either
    CHECK(in_child([&] { held(); return readable(place.allowed / "street" / ".." / ".." / "outside" / "secret.txt") ? 1 : 0; }) == 0);
    CHECK(in_child([&] { held(); return fs::exists(fs::path(getenv("HOME") ? getenv("HOME") : "/root") / ".ssh") && readable(fs::path(getenv("HOME")) / ".ssh") ? 1 : 0; }) == 0);
    CHECK(in_child([&] { held(); return creatable(place.allowed / "new.txt") ? 1 : 0; }) == 0);          // readable is not writable
    CHECK(in_child([&] { held(); return creatable(place.outside / "new.txt") ? 1 : 0; }) == 0);
    CHECK(in_child([&] { held(); return creatable(writable / "new.txt") && readable(writable / "new.txt") ? 0 : 1; }) == 0);
    CHECK(in_child([&] { held(); return readable("/etc/hostname") || readable("/etc/passwd") ? 0 : 1; }) == 0);  // what a program needs of the system stays
    CHECK(in_child([&] { held(); return ::execl("/bin/true", "true", nullptr); }) == 0);                           // also for what it starts
    CHECK(in_child([&] {                                                                                          // and what it starts is held as well
              held();
              return ::execl("/bin/cat", "cat", secret.c_str(), nullptr);
          }) != 0);
    CHECK(in_child([&] { return mcp::confine({place.top / "no such folder"}, {}).why.empty() ? 1 : 0; }) == 0);  // said, not silently passed
    CHECK(fs::exists(writable / "new.txt"));
    CHECK_FALSE(fs::exists(place.outside / "new.txt"));
}

// ---- the line between a window and the program that speaks for it (mcp/local.hpp, mcp/window.hpp)

namespace {
// A runtime folder of the test's own, as the user's would be.
struct Runtime {
    fs::path top, folder;
    std::string before;
    bool had;
    explicit Runtime(const char* name) {
        top = fs::temp_directory_path() / name;
        fs::remove_all(top);
        fs::create_directories(top);
        fs::permissions(top, fs::perms::owner_all);
        const char* old = std::getenv("XDG_RUNTIME_DIR");
        had = old != nullptr, before = old ? old : "";
        setenv("XDG_RUNTIME_DIR", top.c_str(), 1);
        folder = mcp::socket_folder();
    }
    ~Runtime() {
        had ? setenv("XDG_RUNTIME_DIR", before.c_str(), 1) : unsetenv("XDG_RUNTIME_DIR");
        fs::remove_all(top);
    }
};

mode_t mode_of(const fs::path& path) {
    struct stat info{};
    REQUIRE(::lstat(path.c_str(), &info) == 0);
    return info.st_mode;
}

// What a window does at its end of the line, without the window: a document, its editor, and the tools for it.
struct StandIn {
    std::unique_ptr<session::Document> document;
    std::unique_ptr<session::LabelEditor> editor;
    std::unique_ptr<session::Commands> commands;
    std::unique_ptr<mcp::Listener> listener;
    std::string version = MAPBARBER_VERSION;
    bool edits, pictures;
    std::atomic<bool> stop{false};
    std::atomic<int> served{0};
    std::thread thread;
    StandIn(const fs::path& socket, const fs::path& street, bool may_edit, bool may_show = false) : edits(may_edit), pictures(may_show) {
        document = session::Document::open(street.string());
        editor = std::make_unique<session::LabelEditor>(*document);
        editor->show({0, 1});
        commands = std::make_unique<session::Commands>(std::vector<fs::path>{street}, session::CommandLimits{},
                                                       session::CommandOptions{.edits = edits, .writes = false, .pictures = pictures, .window = true});
        commands->attach(*document, *editor, nullptr, street.string());
        listener = std::make_unique<mcp::Listener>(socket);
    }
    void start() {
        thread = std::thread([this] {
            mcp::Connection link;
            const auto run = [&](const std::string& line) {
                commands->progress = [&](std::size_t done, std::size_t total) { link.send(json{{"progress", {done, total}}}.dump()); };
                const std::string answer = commands->call_text(line);
                if (const std::string picture = commands->take_picture(); !picture.empty()) link.send(json{{"picture", mcp::base64(picture)}}.dump());
                link.send(answer);
                ++served;
            };
            while (!stop) {
                pollfd knock{listener->descriptor(), POLLIN, 0};
                if (::poll(&knock, 1, link.open() ? 0 : 20) > 0) {
                    mcp::Connection someone = listener->accept();
                    if (someone.open() && link.open())  // one at a time - unless the one before has left
                        if (const auto line = link.line(0)) run(*line);
                    if (someone.open() && link.open()) someone.send(R"({"ok": false, "error": {"code": "busy", "message": "taken"}})", 200);
                    else if (someone.open() && someone.send(mcp::hello(version, commands->options()).dump(), 200)) link = std::move(someone);
                }
                if (!link.open()) continue;
                if (const auto line = link.line(20)) run(*line);
            }
        });
    }
    void finish() {  // the window closes
        stop = true;
        if (thread.joinable()) thread.join();
        listener.reset();
    }
    ~StandIn() { finish(); }
};
}  // namespace

TEST_CASE("the line to a window: a socket of the user's own, in a folder of the user's own, and lines over it") {
    const Runtime runtime("mapbarber_mcp_line");
    CHECK(runtime.folder == runtime.top / "mapbarber");
    CHECK((mode_of(runtime.folder) & 0777) == 0700);
    const fs::path path = mcp::socket_of(runtime.folder, static_cast<long>(getpid()));
    CHECK(path.filename() == "window-" + std::to_string(getpid()) + ".sock");
    {
        mcp::Listener listener(path);
        CHECK(S_ISSOCK(mode_of(path)));
        CHECK((mode_of(path) & 0777) == 0600);
        CHECK_FALSE(listener.accept().open());  // no one waits
        CHECK(mcp::listening(runtime.folder) == std::vector<fs::path>{path});
        CHECK_THROWS_AS(mcp::Listener(path), std::runtime_error);  // two do not listen at one place
        CHECK(S_ISSOCK(mode_of(path)));          // and the one that does keeps its socket
        while (listener.accept().open()) {}     // whoever only asked whether someone listens

        mcp::Connection program = mcp::connect(path);
        REQUIRE(program.open());
        mcp::Connection window = listener.accept();
        REQUIRE(window.open());
        // lines both ways, whole ones only, in order
        CHECK(program.send("one"));
        CHECK(program.send(R"({"two": 2})"));
        CHECK(window.line(1000) == std::string("one"));
        CHECK(window.lines() == std::vector<std::string>{R"({"two": 2})"});
        CHECK(window.lines().empty());
        CHECK_FALSE(window.line(20).has_value());  // nothing came: not an end
        CHECK(window.open());
        CHECK(window.send("three"));
        CHECK(program.line(1000) == std::string("three"));
        // a line that is too long comes as an empty one, and the next one whole
        {
            std::thread sender([&] { program.send(std::string(mcp::Connection::kLongestLine + 5000, 'x')), program.send("after"); });  // more than the line holds at once
            CHECK(window.line(4000) == std::string());
            CHECK(window.line(4000) == std::string("after"));
            sender.join();
        }
        // a part of a line is no line
        REQUIRE(::send(program.descriptor(), "half", 4, MSG_NOSIGNAL) == 4);
        CHECK_FALSE(window.line(50).has_value());
        REQUIRE(::send(program.descriptor(), " and half\n", 10, MSG_NOSIGNAL) == 10);
        CHECK(window.line(1000) == std::string("half and half"));
        // one side leaves: the other notices, and is closed
        program.close();
        CHECK_FALSE(window.line(1000).has_value());
        CHECK_FALSE(window.open());
        CHECK_FALSE(window.send("anyone?"));
        // a side that does not read does not hold the other up for ever: the line is given up
        {
            mcp::Connection deaf = mcp::connect(path);
            mcp::Connection talker = listener.accept();
            REQUIRE((deaf.open() && talker.open()));
            const auto began = std::chrono::steady_clock::now();
            bool sent = true;
            for (int k = 0; k < 8 && sent; ++k) sent = talker.send(std::string(200'000, 'y'), 300);
            CHECK_FALSE(sent);
            CHECK_FALSE(talker.open());
            CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));
        }
        // a program that floods without reading answers is let go
        mcp::Connection flood = mcp::connect(path);
        mcp::Connection flooded = listener.accept();
        REQUIRE((flood.open() && flooded.open()));
        std::string many;
        for (int k = 0; k < 3000; ++k) many += "x\n";  // thousands of lines at once, and no answer waited for
        REQUIRE(::send(flood.descriptor(), many.data(), many.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(many.size()));
        CHECK(flooded.lines().empty());  // none of it is taken
        CHECK_FALSE(flooded.open());
        CHECK(flood.open());  // it was not the other side that left
    }
    CHECK_FALSE(fs::exists(path));  // a window that closes takes its socket away
    CHECK(mcp::listening(runtime.folder).empty());
    CHECK_FALSE(mcp::connect(path).open());

    // what a process left behind that ended without closing: no one listens there; it is swept, or replaced
    const auto leave_behind = [&] {
        const pid_t child = fork();
        REQUIRE(child >= 0);
        if (child == 0) {
            try {
                new mcp::Listener(mcp::socket_of(runtime.folder, static_cast<long>(getpid())));  // never destroyed
            } catch (...) {
                _exit(3);
            }
            _exit(0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        REQUIRE((WIFEXITED(status) && WEXITSTATUS(status) == 0));
        return mcp::socket_of(runtime.folder, static_cast<long>(child));
    };
    const fs::path stale = leave_behind();
    REQUIRE(fs::exists(stale));
    CHECK(mcp::listening(runtime.folder).empty());
    CHECK_FALSE(mcp::connect(stale).open());
    {
        mcp::Listener again(stale);  // the same place can be listened at again
        CHECK(mcp::listening(runtime.folder) == std::vector<fs::path>{stale});
    }
    const fs::path second = leave_behind();
    // sweeping takes what is a window's socket of a process that is gone, and nothing else
    std::ofstream(runtime.folder / "window-1.sock") << "a file, not a socket";
    std::ofstream(runtime.folder / "notes.txt") << "something else";
    const fs::path third = leave_behind(), plain = runtime.folder / (third.stem().string() + "0.sock");  // of a process number no one has
    std::ofstream(plain) << "a file named like a socket of a process that is gone";
    { mcp::Listener mine(path);
      mcp::sweep(runtime.folder);
      CHECK_FALSE(fs::exists(second));
      CHECK_FALSE(fs::exists(third));
      CHECK(fs::exists(plain));                             // not a socket: not this program's to take away
      CHECK(fs::exists(path));                              // of a process that lives: this one
      CHECK(fs::exists(runtime.folder / "window-1.sock"));  // not a socket
      CHECK(fs::exists(runtime.folder / "notes.txt"));
      CHECK(mcp::listening(runtime.folder) == std::vector<fs::path>{path}); }
    CHECK_FALSE(mcp::connect(runtime.folder / "window-1.sock").open());
    CHECK_THROWS_AS(mcp::Listener(runtime.folder / "window-1.sock"), std::runtime_error);  // something else is in its place: left alone
    CHECK(fs::file_size(runtime.folder / "window-1.sock") == 20);

    // only in a folder that is the user's alone
    const fs::path open_folder = runtime.top / "open";
    fs::create_directories(open_folder);
    fs::permissions(open_folder, fs::perms::owner_all | fs::perms::group_exec | fs::perms::others_exec);
    CHECK_THROWS_AS(mcp::Listener(open_folder / "window-7.sock"), std::runtime_error);
    CHECK_FALSE(fs::exists(open_folder / "window-7.sock"));
    fs::create_directory_symlink(runtime.folder, runtime.top / "linked");  // a link to a private folder is not a private folder
    CHECK_THROWS_AS(mcp::Listener(runtime.top / "linked" / "window-8.sock"), std::runtime_error);
    CHECK_THROWS_AS(mcp::Listener("window-9.sock"), std::runtime_error);
    CHECK_THROWS_AS(mcp::Listener(runtime.folder / (std::string(200, 'n') + ".sock")), std::runtime_error);
    {
        mcp::Listener mine(path);
        CHECK_FALSE(mcp::connect(runtime.top / "linked" / path.filename()).open());  // nor is it reached through the link
        CHECK(mcp::connect(path).open());
    }
    // a runtime folder others can enter is none; without any there is no line
    fs::permissions(runtime.top, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec);
    CHECK_THROWS_AS(mcp::socket_folder(), std::runtime_error);
    fs::permissions(runtime.top, fs::perms::owner_all);
    CHECK_NOTHROW(mcp::socket_folder());
    setenv("XDG_RUNTIME_DIR", "relative/place", 1);
    CHECK_THROWS_AS(mcp::socket_folder(), std::runtime_error);
    setenv("XDG_RUNTIME_DIR", (runtime.top / "nothing here").c_str(), 1);
    CHECK_THROWS_AS(mcp::socket_folder(), std::runtime_error);
    setenv("XDG_RUNTIME_DIR", runtime.top.c_str(), 1);
}

TEST_CASE("speaking for a window: its tools, its answers, how far it is, and what is said when it is not there") {
    const Runtime runtime("mapbarber_mcp_client");
    const Place place("mapbarber_mcp_client_files");
    const fs::path street = place.allowed / "street", socket = mcp::socket_of(runtime.folder, static_cast<long>(getpid()));
    const auto names = [](const std::vector<session::CommandTool>& tools) {
        std::set<std::string> out;
        for (const auto& tool : tools) out.insert(tool.name);
        return out;
    };
    mcp::WindowClient client(MAPBARBER_VERSION, std::nullopt, runtime.folder);
    // no window: the tools of one that looks and suggests, and every call says what to do about it
    std::set<std::string> every;  // without a window: every tool a window can offer, so that a list kept by the client is never too short
    for (const auto& tool : mcp::all_window_tools()) every.insert(tool.name);
    CHECK(every.size() == 23);
    CHECK(names(client.tools()) == every);
    auto answer = client.call("info", json::object(), nullptr);
    CHECK((answer["ok"] == false && answer["error"]["code"] == "no_window"));
    CHECK(answer["error"]["message"].get<std::string>().find("mapbarber --mcp") != std::string::npos);
    CHECK_FALSE(client.connected());
    {
        StandIn window(socket, street, true);
        window.start();
        // the window is there now, and allows more than was told: the tools are others
        answer = client.call("info", json::object(), nullptr);
        REQUIRE(answer["ok"] == true);
        CHECK(answer["result"]["window"] == true);
        CHECK(answer["result"]["path"] == json{{"data", street.string()}});
        CHECK(answer["result"]["looked_at"]["count"] == 2);
        CHECK(client.connected());
        CHECK(client.changed());
        CHECK(names(client.tools()).count("boxes") == 1);
        CHECK_FALSE(client.changed());
        CHECK(names(client.tools()).count("save") == 0);  // a window saves itself
        // the descriptions are the window's own: they say what this window allows
        for (const auto& tool : client.tools())
            if (tool.name == "label") CHECK(tool.input_schema["properties"]["as"]["enum"] == json{"suggestion", "label"});
        // a change goes to the window's document
        answer = client.call("label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}}, nullptr);
        CHECK((answer["ok"] == true && answer["result"]["changed"].get<std::size_t>() > 100));
        // how far a long call is comes through
        std::size_t reports = 0, last_total = 0;
        answer = client.call("suggestions", {{"action", "propagate"}, {"radius", 0.1}}, [&](std::size_t, std::size_t total) { ++reports, last_total = total; });
        CHECK(answer["ok"] == true);
        CHECK(reports >= 10);
        CHECK(last_total > 0);
        // what the window refuses is refused as the window says it
        CHECK(client.call("rules", {{"rule", "all"}}, nullptr)["error"]["code"] == "not_allowed");
        CHECK(client.call("open", {{"path", (place.allowed / "elsewhere").string()}}, nullptr)["ok"] == false);
        const auto refused = client.call("save", json::object(), nullptr);  // the window was not started to let save: said with what to do
        CHECK(refused["error"]["code"] == "not_allowed");
        CHECK(refused["error"]["message"].get<std::string>().find("--mcp-full") != std::string::npos);
        // a second program is told that the window is taken
        mcp::WindowClient other(MAPBARBER_VERSION, std::nullopt, runtime.folder);
        const auto taken = other.call("info", json::object(), nullptr);
        CHECK(taken["error"]["code"] == "no_window");
        CHECK(taken["error"]["message"].get<std::string>().find("another program") != std::string::npos);
        // the window closes in the middle of things
        window.finish();
        CHECK(window.editor->suggestions() > 100);  // what was done there stays there
        answer = client.call("info", json::object(), nullptr);
        CHECK(answer["error"]["code"] == "no_window");
        CHECK_FALSE(client.connected());
    }
    {   // a window again, one that only lets suggest: found again without being told, and the tools are fewer
        StandIn window(socket, street, false);
        window.start();
        CHECK(client.call("info", json::object(), nullptr)["ok"] == true);
        CHECK(client.changed());
        CHECK(names(client.tools()).count("boxes") == 0);
        // several windows: which one is meant must be said
        StandIn second(mcp::socket_of(runtime.folder, 1), street, false);
        second.start();
        mcp::WindowClient undecided(MAPBARBER_VERSION, std::nullopt, runtime.folder);
        const auto which = undecided.call("info", json::object(), nullptr);
        CHECK(which["error"]["code"] == "no_window");
        CHECK(which["error"]["message"].get<std::string>().find("several") != std::string::npos);
        mcp::WindowClient chosen(MAPBARBER_VERSION, 1, runtime.folder);
        CHECK(chosen.call("info", json::object(), nullptr)["ok"] == true);
        CHECK(second.served == 1);
        mcp::WindowClient absent(MAPBARBER_VERSION, 2, runtime.folder);
        CHECK(absent.call("info", json::object(), nullptr)["error"]["code"] == "no_window");
    }
    {   // a window that shows pictures: the tool is there, and the picture comes through the line
        StandIn window(socket, street, false, true);
        window.start();
        mcp::WindowClient fresh(MAPBARBER_VERSION, std::nullopt, runtime.folder);
        CHECK(names(fresh.tools()).count("picture") == 1);
        const auto shown = fresh.call("picture", {{"width", 200}, {"height", 150}}, nullptr);
        REQUIRE(shown["ok"] == true);
        const std::string picture = fresh.take_picture();
        CHECK(picture.compare(0, 11, "iVBORw0KGgo") == 0);
        CHECK(fresh.take_picture().empty());
        CHECK(fresh.call("info", json::object(), nullptr)["ok"] == true);
        CHECK(fresh.take_picture().empty());
    }
    {   // a window of another build is not spoken for
        StandIn window(socket, street, false);
        window.version = "0.0.0-other";
        window.start();
        mcp::WindowClient fresh(MAPBARBER_VERSION, std::nullopt, runtime.folder);
        const auto refused = fresh.call("info", json::object(), nullptr);
        CHECK(refused["error"]["code"] == "no_window");
        CHECK(refused["error"]["message"].get<std::string>().find("version") != std::string::npos);
        CHECK(window.served == 0);
    }
    {   // something that listens there and is no window
        mcp::Listener listener(socket);
        std::atomic<bool> stop{false};
        std::thread noise([&] {
            mcp::Connection link;
            while (!stop) {
                if (!link.open()) {
                    link = listener.accept();
                    if (link.open()) link.send("I am not a window", 200);
                }
                if (link.open()) link.line(20);
                else std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
        mcp::WindowClient fresh(MAPBARBER_VERSION, std::nullopt, runtime.folder);
        CHECK(fresh.call("info", json::object(), nullptr)["error"]["code"] == "no_window");
        stop = true;
        noise.join();
    }
}

#ifdef MAPBARBER_MCP_PROGRAM
namespace {
// The program itself, with pipes to and from it.
struct Program {
    pid_t child = -1;
    int to = -1, from = -1;
    explicit Program(const std::vector<std::string>& arguments) {
        int in[2], out[2];
        REQUIRE((pipe(in) == 0 && pipe(out) == 0));
        child = fork();
        REQUIRE(child >= 0);
        if (child == 0) {
            dup2(in[0], 0), dup2(out[1], 1);
            const int null = ::open("/dev/null", O_WRONLY);
            dup2(null, 2);
            for (int fd = 3; fd < 64; ++fd) ::close(fd);
            std::vector<char*> argv = {const_cast<char*>(MAPBARBER_MCP_PROGRAM)};
            for (const auto& a : arguments) argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);
            execv(MAPBARBER_MCP_PROGRAM, argv.data());
            _exit(127);
        }
        ::close(in[0]), ::close(out[1]);
        to = in[1], from = out[0];
    }
    void say(const std::string& line) const {
        const std::string all = line + "\n";
        REQUIRE(::write(to, all.data(), all.size()) == static_cast<ssize_t>(all.size()));
    }
    json hear() const {  // one line
        std::string line;
        for (char c; ::read(from, &c, 1) == 1 && c != '\n';) line += c;
        return json::parse(line, nullptr, false);
    }
    int finish() {
        ::close(to), to = -1;
        int status = 0;
        waitpid(child, &status, 0);
        ::close(from);
        return WIFEXITED(status) ? WEXITSTATUS(status) : 100;
    }
};
}  // namespace

TEST_CASE("the MCP program, as a client starts it and talks to it") {
    const Place place("mapbarber_mcp_program");
    fs::remove(place.allowed / "street" / "velodyne" / "000015.bin");  // the last frame becomes a link that leads out
    fs::create_symlink(place.outside / "secret.txt", place.allowed / "street" / "velodyne" / "000015.bin");
    Program program({"--root", place.allowed.string()});
    program.say(R"({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}})");
    const auto hello = program.hear();
    REQUIRE(hello["result"]["serverInfo"]["name"] == "mapbarber");
    program.say(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})");
    program.say(R"({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})");
    CHECK(program.hear()["result"]["tools"].size() >= 6);
    const auto call = [&](const char* tool, json arguments) {
        program.say(json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", std::move(arguments)}}}}.dump());
        const auto answer = program.hear();
        REQUIRE(answer.contains("result"));
        return json::parse(answer["result"]["content"][0]["text"].get<std::string>());
    };
    const auto opened = call("open", {{"path", (place.allowed / "street").string()}, {"last_frame", 3}});
    CHECK(opened["ok"] == true);
    CHECK(opened["result"]["frames"] == 16);
    CHECK(call("class_stats", json::object())["result"]["classes"]["count"] == 8);
    CHECK(call("open", {{"path", (place.outside / "secret.txt").string()}})["error"]["code"] == "not_allowed");
    CHECK(call("open", {{"path", (place.allowed / "street").string()}, {"first_frame", 15}})["error"]["code"] == "not_allowed");  // the frame that is a link out
    CHECK(call("info", json::object())["result"]["looked_at"]["count"] == 4);
    // noise, an overlong line, then it still answers
    program.say("this is not JSON");
    CHECK(program.hear()["error"]["code"] == -32700);
    program.say(std::string(400'000, 'x'));
    CHECK(program.hear()["error"]["code"] == -32600);
    program.say(R"({"jsonrpc": "2.0", "id": 9, "method": "ping"})");
    CHECK(program.hear()["id"] == 9);
    CHECK(program.finish() == 0);  // the end of its input is the end of the program

    // without a folder that may be opened it does not start
    CHECK(Program({}).finish() == 2);
    CHECK(Program({"--root", "relative"}).finish() == 1);
    CHECK(Program({"--root", (place.top / "nothing").string()}).finish() == 1);
    CHECK(Program({"--frobnicate"}).finish() == 2);
}

TEST_CASE("the MCP program suggesting, editing and saving: what it offers follows its options, and it writes into the work folder only") {
    const Place place("mapbarber_mcp_program_writes");
    const std::string street = (place.allowed / "street").string();
    const auto started = [&](std::vector<std::string> options) {
        options.insert(options.begin(), {"--root", place.allowed.string()});
        auto program = std::make_unique<Program>(options);
        program->say(R"({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}})");
        REQUIRE(program->hear()["result"]["serverInfo"]["name"] == "mapbarber");
        program->say(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})");
        return program;
    };
    const auto tools = [](Program& program) {
        program.say(R"({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})");
        std::map<std::string, json> out;
        const json listed = program.hear();  // kept: a loop over a part of a temporary would outlive it
        for (const auto& tool : listed["result"]["tools"]) out[tool["name"].get<std::string>()] = tool["annotations"];
        return out;
    };
    const auto call = [](Program& program, const char* tool, json arguments) -> json {
        program.say(json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", std::move(arguments)}}}}.dump());
        const auto answer = program.hear();
        if (!answer.contains("result")) return answer;  // the protocol's own refusal
        return json::parse(answer["result"]["content"][0]["text"].get<std::string>());
    };
    {   // as it comes: it looks and suggests, and has no way to write
        auto program = started({});
        const auto offered = tools(*program);
        CHECK(offered.size() == 14);
        CHECK((offered.count("save") == 0 && offered.count("export") == 0 && offered.count("boxes") == 0 && offered.count("objects") == 0));
        CHECK(offered.at("info")["readOnlyHint"] == true);
        CHECK((offered.at("label")["readOnlyHint"] == false && offered.at("label")["destructiveHint"] == false));
        REQUIRE(call(*program, "open", {{"path", street}, {"last_frame", 1}})["ok"] == true);
        const auto made = call(*program, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}});
        CHECK((made["result"]["as"] == "suggestion" && made["result"]["changed"].get<std::size_t>() > 100));
        CHECK(call(*program, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}, {"as", "label"}})["error"]["code"] == "invalid_argument");
        CHECK(call(*program, "save", json::object())["error"]["code"] == -32602);  // no such tool
        CHECK(program->finish() == 0);
        CHECK_FALSE(fs::exists(place.allowed / "street" / "labels" / "000001.label"));
        CHECK_FALSE(fs::exists(place.allowed / "street" / "mcp_journal.jsonl"));
    }
    {   // allowed to write: a dry run, then the files - in the work folder, and nowhere else
        auto program = started({"--allow-edits", "--allow-writes", "--must-confine"});
        const auto offered = tools(*program);
        CHECK(offered.size() == 19);
        CHECK((offered.at("save")["destructiveHint"] == true && offered.at("export")["destructiveHint"] == true));
        REQUIRE(call(*program, "open", {{"path", street}, {"last_frame", 1}})["ok"] == true);
        REQUIRE(call(*program, "label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}, {"as", "label"}})["result"]["changed"].get<std::size_t>() > 100);
        const auto preview = call(*program, "save", json::object());
        REQUIRE(preview["ok"] == true);
        CHECK(preview["result"]["written"] == false);
        CHECK_FALSE(fs::exists(place.allowed / "street" / "labels" / "000001.label"));
        CHECK(call(*program, "export", {{"folder", (place.outside / "out").string()}, {"formats", {"semantic"}}})["error"]["code"] == "not_allowed");
        CHECK(call(*program, "save", {{"confirm", preview["result"]["confirm"]}})["result"]["written"] == true);
        CHECK(fs::file_size(place.allowed / "street" / "labels" / "000001.label") > 1000);
        std::ifstream journal(place.allowed / "street" / "mcp_journal.jsonl");
        std::string line;
        REQUIRE(std::getline(journal, line));
        CHECK(json::parse(line)["tool"] == "label");
        CHECK(program->finish() == 0);
        CHECK(fs::is_empty(place.outside) == false);  // the secret is still there, and nothing else
        std::size_t outside = 0;
        for (const auto& entry : fs::recursive_directory_iterator(place.outside)) outside += entry.is_regular_file();
        CHECK(outside == 1);
    }
}
TEST_CASE("the MCP program speaking for a window, as a client starts it: held by the kernel, and still it reaches the window") {
    const Runtime runtime("mapbarber_mcp_program_window");
    const Place place("mapbarber_mcp_program_window_files");
    const fs::path street = place.allowed / "street";
    Program program({"--window", "--must-confine"});
    program.say(R"({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}})");
    const auto hello = program.hear();
    REQUIRE(hello["result"]["serverInfo"]["name"] == "mapbarber");
    CHECK(hello["result"]["capabilities"]["tools"]["listChanged"] == true);
    program.say(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})");
    const auto tools = [&] {
        program.say(R"({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})");
        const json listed = program.hear();
        std::set<std::string> out;
        for (const auto& tool : listed["result"]["tools"]) out.insert(tool["name"].get<std::string>());
        return out;
    };
    const auto call = [&](const char* tool, json arguments) {
        program.say(json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", std::move(arguments)}}}}.dump());
        const auto answer = program.hear();
        REQUIRE(answer.contains("result"));
        return json::parse(answer["result"]["content"][0]["text"].get<std::string>());
    };
    CHECK(tools().size() == 23);
    CHECK(call("info", json::object())["error"]["code"] == "no_window");
    {
        StandIn window(mcp::socket_of(runtime.folder, static_cast<long>(getpid())), street, true);
        window.start();
        const auto info = call("info", json::object());
        REQUIRE(info["ok"] == true);
        CHECK(info["result"]["window"] == true);
        CHECK(program.hear()["method"] == "notifications/tools/list_changed");  // this window lets edit: the tools are more
        CHECK(tools().size() == 16);
        CHECK(call("label", {{"class", 3}, {"where", "sphere"}, {"centre", {9.0, -3.0, 0.5}}, {"radius", 3.0}, {"as", "label"}})["result"]["changed"].get<std::size_t>() > 100);
        CHECK(call("open", {{"path", (place.outside / "secret.txt").string()}})["ok"] == false);
        window.finish();
        CHECK(window.editor->dirty());
    }
    CHECK(call("info", json::object())["error"]["code"] == "no_window");
    CHECK(program.finish() == 0);
    // with a window to speak for, the window decides what may be opened and changed
    CHECK(Program({"--window", "--root", place.allowed.string()}).finish() == 2);
    CHECK(Program({"--window", "--allow-edits"}).finish() == 2);
    CHECK(Program({"--window", "--allow-writes"}).finish() == 2);
    CHECK(Program({"--must-confine", "--no-confine", "--window"}).finish() == 2);
    {   // one window of several, by its process number
        StandIn first(mcp::socket_of(runtime.folder, static_cast<long>(getpid())), street, false), second(mcp::socket_of(runtime.folder, 1), street, false);
        first.start(), second.start();
        Program chosen({"--window", "1"});
        chosen.say(R"({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}}})");
        REQUIRE(chosen.hear().contains("result"));
        chosen.say(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})");
        chosen.say(R"({"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "info", "arguments": {}}})");
        CHECK(json::parse(chosen.hear()["result"]["content"][0]["text"].get<std::string>())["ok"] == true);
        CHECK(chosen.finish() == 0);
        CHECK((second.served == 1 && first.served == 0));
    }
}
#endif
