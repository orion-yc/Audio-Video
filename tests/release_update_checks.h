#pragma once

#include "release_update.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

template<typename Check>
void checkReleaseUpdates(Check check)
{
    const QByteArray payload("package bytes");
    const auto digest = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    const QString setup("Audio-Video-MSVC-Setup-2.0.10.exe");
    const QString portable("Audio-Video-MSVC-Portable-2.0.10.zip");
    auto asset = [&](const QString &name) {
        return QJsonObject{{"name", name}, {"size", int(payload.size())},
            {"browser_download_url", "https://github.com/orion-yc/Audio-Video/releases/download/v2.0.10/" + name},
            {"digest", "sha256:" + QString::fromLatin1(digest.toHex())}};
    };
    QJsonObject release{{"tag_name", "v2.0.10"}, {"draft", false}, {"prerelease", false},
                        {"assets", QJsonArray{asset(portable), asset(setup)}}};
    ReleaseUpdate update;
    auto parse = [&](const QString &installed, bool zip = false) {
        return ReleaseUpdate::parse(QJsonDocument(release).toJson(), installed, zip, update);
    };
    check(parse("2.0.9") == ReleaseUpdate::Available && update.filename == setup,
          "version check compares numeric components and selects the matching setup");
    check(update.matches(payload.size(), digest) && !update.matches(payload.size() - 1, digest)
          && !update.matches(payload.size(), QByteArray(32, 0)), "truncated or altered downloads are rejected");
    check(parse("2.0.9", true) == ReleaseUpdate::Available && update.filename == portable,
          "portable editions only download ZIP releases");
    check(parse("2.0.10") == ReleaseUpdate::Current && parse("2.1.0") == ReleaseUpdate::Current
          && update.url.isEmpty(), "same-version and older releases never prompt an install");
    release["prerelease"] = true;
    check(parse("2.0.9") == ReleaseUpdate::Invalid, "prereleases are excluded");
    release["prerelease"] = false;
    auto bad = asset(setup);
    bad.remove("digest");
    release["assets"] = QJsonArray{bad};
    check(parse("2.0.9") == ReleaseUpdate::Invalid, "missing SHA-256 prevents download");
    bad = asset(setup);
    bad["browser_download_url"] = "https://example.invalid/unrelated.exe";
    release["assets"] = QJsonArray{bad};
    check(parse("2.0.9") == ReleaseUpdate::Invalid, "unrelated release assets are excluded");
    check(ReleaseUpdate::allowedRedirect(QUrl("https://release-assets.githubusercontent.com/path"))
          && !ReleaseUpdate::allowedRedirect(QUrl("https://release-assets.githubusercontent.com.example.invalid/path"))
          && !ReleaseUpdate::allowedRedirect(QUrl("http://release-assets.githubusercontent.com/path")),
          "redirects require an exact GitHub asset host over HTTPS");
}
