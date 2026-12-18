// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// The strip under the 3D view of a sequence (timeline.py of the Python version): one tick per frame, two handles for
// the first and last frame shown, and what the view is fixed to while frames change.
#pragma once

#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QToolButton>
#include <QWidget>
#include <set>

#include "i18n.hpp"

namespace mapbarber::app {

class FrameRange : public QWidget {
    Q_OBJECT
public:
    explicit FrameRange(QWidget* parent = nullptr);
    void set_count(int count) { count_ = std::max(count, 1), update(); }
    void set_range(int first, int last) { first_ = std::min(first, last), last_ = std::max(first, last), update(); }
    void set_marks(std::set<int> labeled, std::set<int> changed) { labeled_ = std::move(labeled), changed_ = std::move(changed), update(); }

signals:
    void range_chosen(int first, int last);       // when the mouse is released
    void stepped(int direction, bool whole);      // arrow keys; with Shift a single frame
    void focused(bool on);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    double x_of(int frame) const;
    int frame_at(double x) const;
    int count_ = 1, first_ = 0, last_ = 0, grip_ = 0;
    double pressed_ = 0;
    enum class Drag { None, Either, First, Last, Band } drag_ = Drag::None;
    std::set<int> labeled_, changed_;
};

class TimelineBar : public QFrame {
    Q_OBJECT
public:
    explicit TimelineBar(QWidget* parent = nullptr);
    void set_texts(const Translator& tr);
    void show_range(const Translator& tr, const QStringList& names, int first, int last);
    FrameRange& slider() noexcept { return *slider_; }
    enum class Anchor { World, Lidar, Object };  // what stays put while the frames change
    Anchor anchor() const { return static_cast<Anchor>(std::max(anchor_->currentIndex(), 0)); }
    bool follows_sensor() const { return anchor() == Anchor::Lidar; }

signals:
    void stepped(int direction, bool whole);
    void anchor_changed();

protected:
    void mousePressEvent(QMouseEvent* event) override;

private:
    QToolButton *back_, *forward_;
    FrameRange* slider_;
    QLabel *caption_, *anchor_label_;
    QComboBox* anchor_;
};

}  // namespace mapbarber::app
