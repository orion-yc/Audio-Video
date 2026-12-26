#pragma once

#include <QByteArray>
#include <QUrl>

struct ReleaseUpdate {
    enum Result { Invalid, Current, Available };
    QString version;
    QString filename;
    QUrl url;
    QByteArray digest;
    qint64 bytes = 0;

    static Result parse(const QByteArray &json, const QString &current, bool portable, ReleaseUpdate &out);
    static bool allowedRedirect(const QUrl &url);
    bool matches(qint64 size, const QByteArray &sha256) const;
};
