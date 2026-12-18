// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

// Texts of the interface: the Python version's locales/<code>.json as they are, plus cpp.json for what only the C++
// version says.
#pragma once

#include <QHash>
#include <QString>
#include <initializer_list>
#include <utility>

namespace mapbarber::app {

class Translator {
public:
    explicit Translator(const QString& language = {});  // empty: the system's language
    const QString& language() const noexcept { return language_; }
    static QList<std::pair<QString, QString>> languages();  // code, name
    // The text of `key` with {name} replaced by its value; English, then the key itself, when there is none.
    QString operator()(const char* key, std::initializer_list<std::pair<const char*, QString>> values = {}) const;
    // The same for numbers, written as the text asks for: {d:.3f}, {dx:+.2f}.
    QString numbers(const char* key, std::initializer_list<std::pair<const char*, double>> values) const;

private:
    QString language_;
    QHash<QString, QString> texts_;
};

}  // namespace mapbarber::app
