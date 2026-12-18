// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The window's side of MCP: a language model, through the program `mapbarber-mcp --window`, works on the document the
// user has in front. Off unless the window was started with --mcp. The line is a Unix socket in the user's own runtime
// folder (mapbarber/mcp/local.hpp): no network port, and only processes of the same user get through.
//
// Every request is run in the window's own thread, one at a time, by the page in front; what it changes is drawn, and
// is a step of the page's undo. While the user is in the middle of something, a request is refused ("busy").
#pragma once

#include <QObject>
#include <QSocketNotifier>
#include <deque>
#include <functional>
#include <memory>
#include <string>

#include "mapbarber/mcp/local.hpp"
#include "mapbarber/session/commands.hpp"

namespace mapbarber::app {

class McpLink : public QObject {
    Q_OBJECT
public:
    using Progress = std::function<void(std::size_t done, std::size_t total)>;
    struct Answer {
        std::string text;     // {"ok": …}
        std::string picture;  // the bytes of a PNG file that belongs to it; empty: none
    };
    // Runs one request ({"tool": …, "arguments": …}) and gives the answer; `progress` may be called from another thread.
    using Run = std::function<Answer(const std::string& request, const Progress& progress)>;

    // Listens from now on. `allowed`: what a model may do besides looking and suggesting (edits, pictures, writes,
    // control). Throws std::runtime_error when no socket can be made.
    McpLink(QObject* parent, std::string version, session::CommandOptions allowed, Run run);
    ~McpLink() override;

    bool connected() const noexcept { return link_.open(); }
    const session::CommandOptions& allowed() const noexcept { return allowed_; }
    QString where() const { return QString::fromStdString(listener_->path().string()); }

signals:
    void changed();                               // a program connected, or left
    void ran(const QString& tool, bool ok);       // a request was run

private:
    void let_in();
    void read();
    void work();
    void handle(const std::string& line);
    void gone();

    std::string version_;
    session::CommandOptions allowed_;
    Run run_;
    std::unique_ptr<mcp::Listener> listener_;
    mcp::Connection link_;
    QSocketNotifier* knock_ = nullptr;
    QSocketNotifier* talk_ = nullptr;
    std::deque<std::string> waiting_;
    bool working_ = false;
};

}  // namespace mapbarber::app
