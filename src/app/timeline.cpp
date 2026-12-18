// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "timeline.hpp"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>

namespace mapbarber::app {

namespace {
constexpr double kHandle = 9, kMargin = 16;
const QColor kAccent(79, 156, 247), kLabeled(76, 194, 106), kChanged(242, 182, 50);
const char* kIdle = "QFrame#timeline { border-top: 1px solid rgba(128, 128, 128, 0.35); }";
const char* kActive = "QFrame#timeline { border: 1px solid #4f9cf7; background-color: rgba(79, 156, 247, 0.10); }";
}  // namespace

FrameRange::FrameRange(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::ClickFocus);
    setMinimumHeight(34);
    setCursor(Qt::PointingHandCursor);
}

double FrameRange::x_of(int frame) const { return kMargin + std::max(width() - 2 * kMargin, 1.0) * frame / std::max(count_ - 1, 1); }

int FrameRange::frame_at(double x) const {
    const double share = std::clamp((x - kMargin) / std::max(width() - 2 * kMargin, 1.0), 0.0, 1.0);
    return static_cast<int>(std::lround(share * (count_ - 1)));
}

void FrameRange::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const double middle = height() / 2.0, span = width() - 2 * kMargin;
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(128, 128, 128, 70));
    painter.drawRoundedRect(QRectF(kMargin, middle - 3, span, 6), 3, 3);
    const int step = std::max(1, static_cast<int>(count_ / std::max(span / 6, 1.0)));
    for (int frame = 0; frame < count_; frame += step) {
        const bool changed = changed_.count(frame) > 0, marked = changed || labeled_.count(frame) > 0;
        painter.setPen(QPen(changed ? kChanged : marked ? kLabeled : QColor(150, 150, 150, 120), marked ? 2 : 1));
        painter.drawLine(QPointF(x_of(frame), middle + 6), QPointF(x_of(frame), middle + (marked ? 11 : 8)));
    }
    const double left = x_of(first_), right = x_of(last_);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(kAccent.red(), kAccent.green(), kAccent.blue(), 150));
    painter.drawRoundedRect(QRectF(left, middle - 4, std::max(right - left, 2.0), 8), 4, 4);
    for (const double x : {left, right}) {
        painter.setPen(QPen(palette().color(QPalette::WindowText), 1.5));
        painter.setBrush(kAccent);
        painter.drawRoundedRect(QRectF(x - kHandle / 2, middle - 10, kHandle, 20), 3, 3);
    }
}

void FrameRange::mousePressEvent(QMouseEvent* event) {
    const double x = event->position().x(), left = x_of(first_), right = x_of(last_);
    const bool on_left = std::abs(x - left) <= kHandle, on_right = std::abs(x - right) <= kHandle;
    drag_ = on_left && on_right ? Drag::Either : on_left ? Drag::First : on_right ? Drag::Last : left < x && x < right ? Drag::Band : Drag::None;
    pressed_ = x, grip_ = frame_at(x) - first_;
}

void FrameRange::mouseMoveEvent(QMouseEvent* event) {
    const double x = event->position().x();
    if (drag_ == Drag::Either) {  // the handles lie on each other: the direction picks one
        if (std::abs(x - pressed_) < 2) return;
        drag_ = x > pressed_ ? Drag::Last : Drag::First;
    }
    const int frame = frame_at(x);
    if (drag_ == Drag::First) first_ = std::min(frame, last_);
    else if (drag_ == Drag::Last) last_ = std::max(frame, first_);
    else if (drag_ == Drag::Band) {
        const int wide = last_ - first_;
        first_ = std::clamp(frame - grip_, 0, count_ - 1 - wide), last_ = first_ + wide;
    } else return;
    update();
}

void FrameRange::mouseReleaseEvent(QMouseEvent*) {
    const Drag dragged = std::exchange(drag_, Drag::None);
    if (dragged != Drag::None && dragged != Drag::Either) emit range_chosen(first_, last_);
}

void FrameRange::keyPressEvent(QKeyEvent* event) {
    if (event->key() != Qt::Key_Left && event->key() != Qt::Key_Right) return QWidget::keyPressEvent(event);
    emit stepped(event->key() == Qt::Key_Left ? -1 : 1, !(event->modifiers() & Qt::ShiftModifier));
}

void FrameRange::focusInEvent(QFocusEvent* event) { QWidget::focusInEvent(event), emit focused(true); }
void FrameRange::focusOutEvent(QFocusEvent* event) { QWidget::focusOutEvent(event), emit focused(false); }

TimelineBar::TimelineBar(QWidget* parent) : QFrame(parent) {
    setObjectName("timeline");
    setStyleSheet(kIdle);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(8, 4, 8, 4);
    back_ = new QToolButton(this), forward_ = new QToolButton(this);
    back_->setText("◀"), forward_->setText("▶");
    slider_ = new FrameRange(this);
    caption_ = new QLabel(this);
    caption_->setMinimumWidth(260);
    anchor_label_ = new QLabel(this);
    anchor_ = new QComboBox(this);
    anchor_->setFocusPolicy(Qt::NoFocus);
    anchor_->addItems({"world", "lidar", "object"});
    row->addWidget(back_), row->addWidget(slider_, 1), row->addWidget(forward_), row->addWidget(caption_), row->addWidget(anchor_label_), row->addWidget(anchor_);
    connect(back_, &QToolButton::clicked, this, [this] { emit stepped(-1, false); });
    connect(forward_, &QToolButton::clicked, this, [this] { emit stepped(1, false); });
    connect(slider_, &FrameRange::stepped, this, &TimelineBar::stepped);
    connect(slider_, &FrameRange::focused, this, [this](bool on) { setStyleSheet(on ? kActive : kIdle); });
    connect(anchor_, &QComboBox::currentIndexChanged, this, &TimelineBar::anchor_changed);
}

void TimelineBar::set_texts(const Translator& tr) {
    back_->setToolTip(tr("frames_previous") + "  ( , )"), forward_->setToolTip(tr("frames_next") + "  ( . )");
    slider_->setToolTip(tr("timeline_tip"));
    anchor_label_->setText(tr("anchor")), anchor_->setToolTip(tr("anchor_tip"));
    const QSignalBlocker quiet(anchor_);
    anchor_->setItemText(0, tr("anchor_world")), anchor_->setItemText(1, tr("anchor_lidar")), anchor_->setItemText(2, tr("anchor_object"));
}

void TimelineBar::show_range(const Translator& tr, const QStringList& names, int first, int last) {
    slider_->set_count(static_cast<int>(names.size())), slider_->set_range(first, last);
    caption_->setText(tr("timeline_caption", {{"first", names[first]}, {"last", names[last]}, {"n", QString::number(last - first + 1)},
                                              {"total", QString::number(names.size())}}));
}

void TimelineBar::mousePressEvent(QMouseEvent* event) { slider_->setFocus(Qt::MouseFocusReason), event->accept(); }

}  // namespace mapbarber::app
