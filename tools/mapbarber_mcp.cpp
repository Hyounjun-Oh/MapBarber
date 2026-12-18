// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The MCP server of MapBarber: a program a client such as Claude Code starts and talks to over standard input and
// output (one JSON-RPC message a line). Nothing is ever printed to standard output but answers; what a person should
// know goes to standard error.
//
//   claude mcp add mapbarber -- <folder>/build/app/mapbarber-mcp --root /data/lidar
//   claude mcp add mapbarber-window -- <folder>/build/app/mapbarber-mcp --window
//
// With --root it works on its own: it opens files only below the folders given, and has the kernel hold it to that
// (Landlock). Without further options it looks and suggests; --allow-edits lets it label directly, --allow-writes lets
// it save and export into the work folder of the open document (the kernel then lets it write below the roots).
//
// With --window it speaks for a MapBarber window started with --mcp: the tools work on the document the user has in
// front there. It opens no file at all then, only the window's socket in the user's runtime folder. See docs/MCP.md.
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "mapbarber/mcp/confine.hpp"
#include "mapbarber/mcp/host.hpp"
#include "mapbarber/mcp/window.hpp"

namespace {
int usage(int code) {
    std::cerr << "usage: mapbarber-mcp --root FOLDER [--root FOLDER …] [--allow-edits] [--allow-writes] [--allow-pictures] [--eval-dir DIR] [--must-confine] [--no-confine]\n"
                 "       mapbarber-mcp --window [PID] [--must-confine] [--no-confine]\n"
                 "An MCP server over standard input and output for looking at LiDAR point clouds, frames, labels and 3D boxes,\n"
                 "and for suggesting labels.\n"
                 "  --root FOLDER    a folder below which files may be opened (absolute path; at least one)\n"
                 "  --allow-edits    labels may be given directly, suggestions accepted, objects and boxes made (in memory)\n"
                 "  --allow-writes   `save` and `export` are offered: files are written into the open document's work folder,\n"
                 "                   after a dry run and a confirmation\n"
                 "  --allow-pictures `picture` is offered: pictures of the points, which go to the model's provider\n"
                 "  --eval-dir DIR   `snapshot` writes the labels into DIR without asking, and every call is recorded there\n"
                 "  --window [PID]   speak for the MapBarber window started with --mcp (the one with that process number,\n"
                 "                   when several are): the tools work on the document in front there\n"
                 "  --must-confine   do not start unless the kernel can hold the program to those folders (Landlock)\n"
                 "  --no-confine     do without that (the program's own checks of every path stay)\n"
                 "  --version        print the version\n";
    return code;
}

// Line by line from standard input, and never more of a line than a message may have: the rest of an overlong one is
// passed over. `after` runs when a message has been dealt with.
void serve(mapbarber::mcp::Server& server, const std::function<void()>& after = {}) {
    std::string line;
    bool overlong = false;
    for (int c = std::getc(stdin);; c = std::getc(stdin)) {
        if (c == '\n' || c == EOF) {
            server.receive(overlong ? std::string(mapbarber::mcp::Server::kLargestMessage + 1, ' ') + "x" : line);
            if (after) after();
            line.clear(), overlong = false;
            if (c == EOF) break;
        } else if (line.size() <= mapbarber::mcp::Server::kLargestMessage) {
            line += static_cast<char>(c);
        } else {
            overlong = true;
        }
    }
}

void answer(const std::string& line) {
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}
}  // namespace

int main(int argc, char** argv) {
    std::vector<std::filesystem::path> roots;
    bool must = false, confine = true, window = false;
    std::optional<long> pid;
    mapbarber::session::CommandOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--root" && i + 1 < argc) roots.emplace_back(argv[++i]);
        else if (option == "--allow-edits") options.edits = true;
        else if (option == "--allow-writes") options.writes = true;
        else if (option == "--allow-pictures") options.pictures = true;
        else if (option == "--eval-dir" && i + 1 < argc) options.eval_folder = argv[++i];
        else if (option == "--window") {
            window = true;
            if (const std::string next = i + 1 < argc ? argv[i + 1] : ""; !next.empty() && next.size() <= 9 && std::all_of(next.begin(), next.end(), [](unsigned char c) { return std::isdigit(c); }))
                pid = std::stol(next), ++i;
        } else if (option == "--must-confine") must = true;
        else if (option == "--no-confine") confine = false;
        else if (option == "--version") return std::cout << "mapbarber-mcp " << MAPBARBER_VERSION << "\n", 0;
        else if (option == "-h" || option == "--help") return usage(0);
        else return std::cerr << "mapbarber-mcp: unknown option " << option << "\n", usage(2);
    }
    if (must && !confine) return std::cerr << "mapbarber-mcp: --must-confine and --no-confine do not go together\n", 2;
    if (window && (!roots.empty() || options.edits || options.writes || options.pictures || !options.eval_folder.empty()))
        return std::cerr << "mapbarber-mcp: with --window the window decides what may be opened, changed and shown: --root and the --allow options do not go with it\n", 2;
    if (!window && roots.empty()) return std::cerr << "mapbarber-mcp: no folder was given that may be opened (--root), and no window to speak for (--window)\n", usage(2);
    const auto held_to = [&](const std::vector<std::filesystem::path>& readable, const std::vector<std::filesystem::path>& writable, const char* what) {
        if (!confine) return true;
        const auto held = mapbarber::mcp::confine(readable, writable);
        if (held.files) std::cerr << "mapbarber-mcp: held by the kernel to " << what << (held.network ? ", without network" : "") << " (Landlock " << held.abi << ")\n";
        else std::cerr << "mapbarber-mcp: not held by the kernel (" << held.why << "); the program's own checks stay\n";
        return held.files || !must;
    };
    try {
        if (window) {
            // No file is opened here: only the line to the window, in the user's runtime folder.
            std::vector<std::filesystem::path> folders;
            try {
                folders.push_back(mapbarber::mcp::socket_folder());
            } catch (const std::exception& problem) {
                std::cerr << "mapbarber-mcp: " << problem.what() << "\n";
            }
            mapbarber::mcp::WindowClient client(MAPBARBER_VERSION, pid);
            if (!held_to(folders, {}, "the folder of the window's socket")) return 1;
            std::cerr << "mapbarber-mcp: speaking for the MapBarber window started with --mcp" << (pid ? " (process " + std::to_string(*pid) + ")" : "") << "\n";
            mapbarber::mcp::Server server(mapbarber::mcp::host_of(client, MAPBARBER_VERSION), answer);
            serve(server, [&] {
                if (client.changed()) server.tools_changed();  // the window allows other things than was told
            });
            return 0;
        }
        mapbarber::session::Commands commands(roots, {}, options);
        std::cerr << "mapbarber-mcp: looking and suggesting" << (options.edits ? ", editing in memory" : "") << (options.pictures ? ", giving pictures" : "")
                  << (options.writes ? ", writing into work folders after confirmation" : ", writing nothing") << "\n";
        std::vector<std::filesystem::path> writable;  // with leave to write: below the roots; and the evaluation folder
        if (options.writes) writable = commands.roots();
        if (!options.eval_folder.empty()) writable.push_back(std::filesystem::canonical(options.eval_folder));
        if (!held_to(options.writes ? std::vector<std::filesystem::path>{} : commands.roots(), writable, "the folders given")) return 1;
        auto host = mapbarber::mcp::host_of(commands, MAPBARBER_VERSION);
        // Why a tool failed is told in full to the person at the computer (standard error), never to the model.
        host.call = [&commands, call = host.call](const std::string& tool, const nlohmann::ordered_json& arguments, const mapbarber::mcp::Progress& progress) {
            auto answer = call(tool, arguments, progress);
            if (answer && !answer->value("ok", false)) std::cerr << "mapbarber-mcp: " << tool << ": " << commands.last_detail() << "\n";
            return answer;
        };
        mapbarber::mcp::Server server(std::move(host), answer);
        serve(server);
    } catch (const std::exception& problem) {
        std::cerr << "mapbarber-mcp: " << problem.what() << "\n";
        return 1;
    }
    return 0;
}
