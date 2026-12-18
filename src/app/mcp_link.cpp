// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "mcp_link.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QPointer>
#include <nlohmann/json.hpp>
#include <unistd.h>

#include "mapbarber/mcp/window.hpp"

namespace mapbarber::app {

using json = nlohmann::ordered_json;

namespace {
constexpr std::size_t kMostWaiting = 64;  // requests not yet run: a program that sends more is not waiting for answers
std::string refusal(const char* code, const char* message) { return json{{"ok", false}, {"error", {{"code", code}, {"message", message}}}}.dump(); }
}  // namespace

McpLink::McpLink(QObject* parent, std::string version, session::CommandOptions allowed, Run run)
    : QObject(parent), version_(std::move(version)), allowed_(allowed), run_(std::move(run)) {
    allowed_.window = true;
    const auto folder = mcp::socket_folder();
    mcp::sweep(folder);  // sockets of windows that are gone
    listener_ = std::make_unique<mcp::Listener>(mcp::socket_of(folder, static_cast<long>(::getpid())));
    knock_ = new QSocketNotifier(listener_->descriptor(), QSocketNotifier::Read, this);
    connect(knock_, &QSocketNotifier::activated, this, &McpLink::let_in);
}

McpLink::~McpLink() = default;

void McpLink::let_in() {
    mcp::Connection someone = listener_->accept();
    if (!someone.open()) return;
    if (link_.open()) {  // one program at a time - unless the one before has left and that was not yet noticed
        for (auto& line : link_.lines()) waiting_.push_back(std::move(line));
        if (!link_.open()) gone();
    }
    if (link_.open()) {
        someone.send(refusal("busy", "this MapBarber window is already serving another program"), 200);
        return;
    }
    if (!someone.send(mcp::hello(version_, allowed_).dump(), 200)) return;  // it only asked whether someone listens
    link_ = std::move(someone);
    waiting_.clear();
    talk_ = new QSocketNotifier(link_.descriptor(), QSocketNotifier::Read, this);
    connect(talk_, &QSocketNotifier::activated, this, &McpLink::read);
    emit changed();
}

void McpLink::gone() {
    if (talk_) talk_->setEnabled(false), talk_->deleteLater(), talk_ = nullptr;
    link_.close();
    waiting_.clear();
    emit changed();
}

void McpLink::read() {
    for (auto& line : link_.lines()) waiting_.push_back(std::move(line));
    if (!link_.open() || waiting_.size() > kMostWaiting) return gone();
    work();
}

void McpLink::work() {
    if (working_) return;  // a request is being run, and this is its waiting loop: the rest comes after it
    working_ = true;
    const QPointer<McpLink> alive(this);
    while (alive && link_.open() && !waiting_.empty()) {
        const std::string line = std::move(waiting_.front());
        waiting_.pop_front();
        handle(line);
    }
    if (alive) working_ = false;
}

void McpLink::handle(const std::string& line) {
    const json request = line.empty() ? json() : json::parse(line, nullptr, false);  // an empty line: one that was too long
    const QString tool = request.is_object() && request.contains("tool") && request["tool"].is_string() ? QString::fromStdString(request["tool"].get<std::string>()).left(32) : QString();
    // How far a long request is, told at most five times a second, from the window's own thread whoever reports it.
    const QPointer<McpLink> alive(this);
    QElapsedTimer since;
    since.start();
    qint64 told = -1000;
    const Progress progress = [&, alive](std::size_t done, std::size_t total) {
        if (const qint64 now = since.elapsed(); now - told < 200) return;
        else told = now;
        QMetaObject::invokeMethod(
            this, [this, alive, done, total] {
                if (alive && link_.open()) link_.send(json{{"progress", {done, total}}}.dump());
            },
            Qt::QueuedConnection);
    };
    const Answer answer = run_(line, progress);
    if (!alive) return;
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);  // progress still on its way goes out before the answer
    const json parsed = json::parse(answer.text, nullptr, false);
    emit ran(tool, parsed.is_object() && parsed.value("ok", false));
    if (link_.open() && !answer.picture.empty() && !link_.send(json{{"picture", mcp::base64(answer.picture)}}.dump())) return gone();
    if (link_.open() && !link_.send(answer.text)) gone();
}

}  // namespace mapbarber::app
