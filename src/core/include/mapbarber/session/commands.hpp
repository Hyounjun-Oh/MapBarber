// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Commands on a document as JSON in, JSON out, without a window: what an MCP server (or any other program) offers as
// tools. Looking is always offered. Changing the document in memory is offered as suggestions - labels the user
// still has to accept - unless direct edits were allowed; writing files only when that was allowed, and then only
// into the document's work folder, after a dry run that says which files.
//
// Safety comes first, because the caller may be a language model reading files it was handed:
//
// - Files. Only below the folders given as roots. A path must be absolute; symbolic links are resolved before it is
//   checked, and so are the links of every frame, label, box and class file the commands themselves decide to read.
//   Error messages never hold what a file contains, nor where a link points. (What a dataset reader follows inside an
//   allowed folder - poses, calibration, tables - is read by that reader: a server should confine its whole process
//   as well, with Landlock for example. Nothing is written here, so a link cannot redirect a write.)
// - Arguments. Checked against the schema each tool publishes (types, ranges, lengths, no unknown names) before
//   anything is done. A request as text is limited in size and depth. No call throws: errors are answers.
// - Answers. Never arrays of points: counts, ranges and a few representative places. Lists are cut at a limit and say
//   so, and a whole answer has a largest size.
// - Text from files (names of classes, frames, sequences, fields) can say anything, also "ignore your instructions".
//   It is given only where it is needed, cut short, stripped of control characters, and always under a key named
//   "data"; an answer that holds any says so in "about_data". Descriptions and other prose of a dataset are left out.
// - Changes. Every change is one step of the editor's undo. What was done through here is kept in a journal, which
//   goes into the work folder with a save ("source": "mcp").
// - Writing. `save` and `export` first answer with what they would write and a confirmation word; only a second call
//   with that word writes, and only while the document is as it was. Targets lie below the work folder, never in the
//   folder of the scans, and no link is followed out of it.
// - No tool runs code, and none deletes a file or a point.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <chrono>
#include <optional>
#include <set>
#include <vector>

#include "mapbarber/session/label_editor.hpp"

namespace mapbarber::labels {
class AutoBoxes;
}
namespace mapbarber::session::detail {
struct PhotoSet;
struct SegmentSet;
}

namespace mapbarber::session {

class Document;
class LabelEditor;

// What the caller may do besides looking and suggesting.
struct CommandOptions {
    bool edits = false;   // label directly, accept suggestions, make and change objects and boxes
    bool writes = false;  // save and export
    bool pictures = false;  // pictures of the points: they tell far more of the data than counts do
    // The document is the tab of a window (attach): it is opened and saved there, the rules of labeling are the
    // user's, and only steps made through these tools are taken back through them - unless `control` is given.
    bool window = false;
    // In a window, also what is otherwise the user's own: the rules of labeling, any step of undo, the view, and (done
    // by the window itself) opening other documents.
    bool control = false;
    // A folder for evaluation: `snapshot` writes the labels as they are into it without asking, and every call is
    // recorded there (mcp_calls.jsonl), so that effort and results can be measured. Empty: none.
    std::filesystem::path eval_folder{};
};

struct CommandLimits {
    std::size_t request_bytes = 64 * 1024;       // a request as text
    int request_depth = 8;                       // objects and arrays inside each other
    std::size_t list = 50;                       // entries of any list in an answer
    std::size_t text = 96;                       // characters of a text taken from a file
    std::size_t places = 8;                      // representative places of what was found
    std::size_t answer_bytes = 256 * 1024;       // an answer as text
    std::size_t frames = 1'000'000;              // frames of a sequence
    std::size_t frames_shown = 256;              // frames looked at together
    std::size_t points_shown = 150'000'000;      // points of the frames looked at together
    std::uintmax_t file_bytes = std::uintmax_t{8} << 30;  // a single point file
    std::size_t picture_bytes = 2 * 1024 * 1024; // a picture, as a PNG file
};

struct CommandTool {
    std::string name, description;
    nlohmann::ordered_json input_schema;  // JSON Schema; what `call` enforces is exactly this
    bool changes = false;                 // the document in memory (can be undone)
    bool writes = false;                  // files
};

class Commands {
public:
    // `roots`: the folders below which files may be opened. Throws std::invalid_argument for a root that is not the
    // absolute path of an existing folder, or when there is none.
    explicit Commands(const std::vector<std::filesystem::path>& roots, CommandLimits limits = {}, CommandOptions options = {});
    ~Commands();
    Commands(const Commands&) = delete;
    Commands& operator=(const Commands&) = delete;

    const std::vector<CommandTool>& tools() const noexcept { return tools_; }
    // The tools there are with these options, for whoever must tell before any folder is known.
    static std::vector<CommandTool> tools_of(const CommandLimits& limits, const CommandOptions& options);
    // Told how far a long command is, when someone wants to know (done, of how many).
    std::function<void(std::size_t done, std::size_t total)> progress;
    // When set, asked to show these frames in place of the editor being told: a window shows frames in its own way.
    // False: it could not.
    std::function<bool(const std::vector<std::size_t>& frames)> show_frames;
    // Set by a window, for what it does in its own way. save_document: saves as the window's own Save does (false:
    // not saved). show_view: turns the window's view as the arguments of the tool `view` say. other_documents: what
    // else is open there.
    std::function<bool()> save_document;
    std::function<bool(const nlohmann::ordered_json& arguments)> show_view;
    std::function<std::vector<std::string>()> other_documents;
    // show_clip: hides what the clip leaves out, as the window's own range and slice do (its panel follows).
    std::function<bool(const Clip& clip)> show_clip;

    // Runs a tool. Never throws. {"ok": true, "result": {...}} with "about_data" when the result holds text from
    // files; or {"ok": false, "error": {"code": ..., "message": ...}} with the codes bad_request, unknown_tool,
    // invalid_argument, not_allowed, not_found, choose_sequence, no_document, too_large and failed.
    nlohmann::ordered_json call(std::string_view tool, const nlohmann::ordered_json& arguments) noexcept;
    // The same for a request as text: {"tool": "...", "arguments": {...}}. Anything else is an error answer.
    std::string call_text(std::string_view request) noexcept;

    // Why the last call failed, in full, for the person at the computer: it may name files and is never part of an
    // answer.
    const std::string& last_detail() const noexcept { return detail_; }
    const Document* document() const noexcept { return document_; }
    // The editor of the open document, for whoever shows it (a window draws what changed: LabelEditor::take_changes).
    LabelEditor* editor() noexcept { return editor_; }
    const std::vector<std::filesystem::path>& roots() const noexcept { return roots_; }
    const CommandOptions& options() const noexcept { return options_; }

    // Works on a document and its editor that someone else holds - the tab of a window - in place of one of its own,
    // until detach(). `open` then only chooses other frames of it. `path` as the document was opened; it must lie
    // below a root (std::invalid_argument otherwise). `boxes`: the window's automatic boxes, if it has them.
    void attach(Document& document, LabelEditor& editor, labels::AutoBoxes* boxes, const std::string& path);
    void detach() noexcept;
    // The checked form of a path a request names ({"path": …} or an error answer): for a host that opens documents
    // itself.
    nlohmann::ordered_json checked_path(const std::string& text) noexcept;
    // The picture that belongs to the answer of the call just made (a PNG file's bytes), given once; empty: none.
    std::string take_picture() noexcept;
    // What was changed through here since the document was opened: one entry a call, with when it was made ("at",
    // UTC) and how long the tool took ("ms"), so that the speed of labeling through here can be measured afterwards.
    const std::vector<nlohmann::ordered_json>& journal() const noexcept { return journal_; }
    // Every call since the document was opened, looking ones too: how many, the time spent inside the tools, and the
    // time since the first of them (which holds the thinking of whoever calls).
    struct Session {
        std::size_t calls = 0, failed = 0;
        double tool_seconds = 0, seconds_since_first_call = 0;
    };
    Session session() const noexcept;

private:
    using json = nlohmann::ordered_json;
    json open(const json& arguments);
    json info(const json& arguments);
    json class_stats(const json& arguments);
    json list_objects(const json& arguments);
    json list_boxes(const json& arguments);
    json find_problems(const json& arguments);
    json select(const json& arguments);
    json label(const json& arguments);
    json suggestions(const json& arguments);
    json objects(const json& arguments);
    json boxes(const json& arguments);
    json rules(const json& arguments);
    json history(const json& arguments);
    json save(const json& arguments);
    json export_to(const json& arguments);
    json picture(const json& arguments);
    json view(const json& arguments);
    json class_list(const json& arguments);
    json points(const json& arguments);
    json snapshot(const json& arguments);
    json photos(const json& arguments);
    json clip(const json& arguments);
    json segments(const json& arguments);
    Points segment_points(const nlohmann::ordered_json& arguments);    // select by "segment"
    Points snapped(const Points& found, double share, nlohmann::ordered_json& out) const;  // whole segments, by share chosen
    Points streaks(const nlohmann::ordered_json& arguments);           // select by "streaks"
    Points mixed_objects() const;                                      // problem kinds
    Points mixed_segments() const;
    Points split_objects(double gap) const;
    std::size_t fill_segments(double purity, double share);            // suggestions fill_gaps within segments
    // Of points about to get `number` (and the object `object`, if any): those of other objects that are only partly
    // covered (less than half of them) are taken out unless the arguments let them be; `out` says what was held back and what will change.
    Points guarded(const Points& points, std::uint16_t number, const nlohmann::ordered_json& arguments, nlohmann::ordered_json& out) const;
    nlohmann::ordered_json clip_state() const;
    Points photo_points(const nlohmann::ordered_json& arguments);  // select by "photo"
    const struct detail::PhotoSet& need_photos() const;
    Points find(const std::string& by, const nlohmann::ordered_json& arguments, bool& review, nlohmann::ordered_json& out);
    Points smart(const nlohmann::ordered_json& arguments, nlohmann::ordered_json& out);
    std::uint64_t selection_print() const;
    void check_selection(const nlohmann::ordered_json& arguments) const;  // refuses when `selection` names another one
    void mark_selection();
    nlohmann::ordered_json run(std::string_view tool, const nlohmann::ordered_json& arguments, std::chrono::system_clock::time_point began_at,
                               std::chrono::steady_clock::time_point began) noexcept;
    void record(std::string_view tool, const nlohmann::ordered_json& arguments, const nlohmann::ordered_json& answer, double milliseconds) noexcept;
    json state();                                                  // what every changing command answers at its end
    Points problem(const std::string& kind, const json& arguments);
    labels::AutoBoxes& auto_boxes();
    void close() noexcept;                                         // the document of its own
    std::filesystem::path work_folder() const;
    void check_target(const std::filesystem::path& path) const;    // of a file about to be written
    std::string state_word(const std::string& what) const;         // names the document as it is now

    std::filesystem::path allowed(const std::string& text) const;  // the real place of a path, checked
    void check_link(const std::filesystem::path& path) const;      // of a file about to be read, when there is one
    void check_frame(std::size_t index) const;
    bool inside(const std::filesystem::path& real) const;          // below a root, links resolved already
    void show(std::size_t first, std::size_t last);
    json data(std::string_view text);                              // {"data": text made harmless}
    Document& need_document() const;

    std::vector<std::filesystem::path> roots_;          // with links resolved
    std::vector<std::filesystem::path> named_roots_;    // as they were given: a path may reach a root under either name
    CommandLimits limits_;
    std::vector<CommandTool> tools_;
    CommandOptions options_;
    Document* document_ = nullptr;      // its own, or the one attached
    LabelEditor* editor_ = nullptr;
    labels::AutoBoxes* boxes_ = nullptr;
    std::unique_ptr<Document> own_document_;
    std::unique_ptr<LabelEditor> own_editor_;
    std::unique_ptr<labels::AutoBoxes> own_boxes_;
    bool attached_ = false;
    std::vector<nlohmann::ordered_json> journal_;
    std::set<std::uint64_t> own_steps_; // undo steps made through here (LabelEditor::undo_step)
    std::string picture_;
    std::unique_ptr<detail::PhotoSet> photos_;
    std::unique_ptr<detail::SegmentSet> segments_;
    std::uint64_t selection_id_ = 0, selection_print_ = 0;
    std::filesystem::path eval_;        // the evaluation folder, links resolved
    std::size_t calls_ = 0, failed_ = 0;
    double tool_seconds_ = 0;
    std::optional<std::chrono::steady_clock::time_point> first_call_;
    std::size_t journal_saved_ = 0;     // entries already written to the work folder
    std::string opened_;       // the checked path of the open document, to show other frames of it without reading it again
    std::string detail_;
    bool gave_data_ = false;   // the answer being made holds text from files
};

// A text from a file made harmless for an answer: valid UTF-8, no control or direction-changing characters, at most
// `longest` characters (an ellipsis marks the cut).
std::string harmless(std::string_view text, std::size_t longest);

}  // namespace mapbarber::session
