// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Hyounjun Oh - MapBarber, https://github.com/Hyounjun-Oh/MapBarber

#include "i18n.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

namespace mapbarber::app {

namespace {
QJsonObject read(const QString& name) {
    QFile file(":/locales/" + name + ".json");
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}
}  // namespace

QList<std::pair<QString, QString>> Translator::languages() {
    return {{"en", "English"}, {"ko", "한국어"}, {"ja", "日本語"}, {"zh", "简体中文"}, {"de", "Deutsch"}, {"es", "Español"}};
}

Translator::Translator(const QString& wanted) : language_(wanted.isEmpty() ? QLocale::system().name().left(2).toLower() : wanted) {
    bool known = false;
    for (const auto& [code, _] : languages()) known = known || code == language_;
    if (!known) language_ = "en";
    const QJsonObject own = read("cpp");
    for (const QString& code : {QString("en"), language_})  // English first, so that nothing is missing
        for (const QJsonObject& table : {read(code), own.value(code).toObject()})
            for (auto it = table.begin(); it != table.end(); ++it) texts_[it.key()] = it.value().toString();
}

QString Translator::operator()(const char* key, std::initializer_list<std::pair<const char*, QString>> values) const {
    QString text = texts_.value(QString::fromLatin1(key), QString::fromLatin1(key));
    for (const auto& [name, value] : values) text.replace("{" + QString::fromLatin1(name) + "}", value);
    return text;
}

QString Translator::numbers(const char* key, std::initializer_list<std::pair<const char*, double>> values) const {
    static const QRegularExpression field("\\{(\\w+):(\\+?)\\.(\\d)f\\}");
    const QString text = texts_.value(QString::fromLatin1(key), QString::fromLatin1(key));
    QString out;
    qsizetype from = 0;
    for (auto it = field.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        out += text.mid(from, match.capturedStart() - from);
        from = match.capturedEnd();
        for (const auto& [name, value] : values)
            if (match.captured(1) == QLatin1String(name)) out += (value >= 0 && !match.captured(2).isEmpty() ? "+" : "") + QString::number(value, 'f', match.captured(3).toInt());
    }
    out += text.mid(from);
    for (const auto& [name, value] : values) out.replace("{" + QString::fromLatin1(name) + "}", QString::number(value, 'f', 0));
    return out;
}

}  // namespace mapbarber::app
