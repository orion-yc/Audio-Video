#include "release_update.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVersionNumber>

namespace {
QVersionNumber parseVersion(const QString &version)
{
    static const QRegularExpression format(
        QStringLiteral(R"(\A(0|[1-9][0-9]{0,4})(?:\.(?:0|[1-9][0-9]{0,4})){2}\z)"));
    if (!format.match(version).hasMatch()) return {};
    const auto parsed = QVersionNumber::fromString(version);
    for (int n : parsed.segments()) if (n > 65535) return {};
    return parsed;
}
}

ReleaseUpdate::Result ReleaseUpdate::parse(const QByteArray &json, const QString &current,
                                           bool portable, ReleaseUpdate &out)
{
    out = {};
    const auto release = QJsonDocument::fromJson(json).object();
    const QString tag = release.value("tag_name").toString();
    if (!tag.startsWith('v') || release.value("draft").toBool(true)
        || release.value("prerelease").toBool(true)) return Invalid;
    const QString version = tag.mid(1);
    const auto installed = parseVersion(current), latest = parseVersion(version);
    if (latest.isNull() || installed.isNull()) return Invalid;
    if (latest <= installed) return Current;

    const QString name = (portable ? QStringLiteral("Audio-Video-MSVC-Portable-%1.zip")
                                   : QStringLiteral("Audio-Video-MSVC-Setup-%1.exe")).arg(version);
    const QUrl expected(QStringLiteral("https://github.com/orion-yc/Audio-Video/releases/download/%1/%2")
                            .arg(tag, name));
    static const QRegularExpression hashFormat(QStringLiteral(R"(\Asha256:[a-fA-F0-9]{64}\z)"));
    for (const auto &asset : release.value("assets").toArray()) {
        const auto file = asset.toObject();
        if (file.value("name").toString() != name) continue;
        const auto hash = file.value("digest").toString();
        const auto size = file.value("size").toInteger();
        if (file.value("browser_download_url").toString() != expected.toString()
            || !hashFormat.match(hash).hasMatch() || size < 1 || size > 512LL * 1024 * 1024)
            return Invalid;
        out = {version, name, expected, QByteArray::fromHex(hash.mid(7).toLatin1()), size};
        return Available;
    }
    return Invalid;
}

bool ReleaseUpdate::allowedRedirect(const QUrl &url)
{
    return url.scheme() == "https" && url.userInfo().isEmpty() && url.port(443) == 443
        && (url.host() == "release-assets.githubusercontent.com" || url.host() == "objects.githubusercontent.com");
}

bool ReleaseUpdate::matches(qint64 size, const QByteArray &sha256) const
{
    return bytes > 0 && bytes == size && digest.size() == 32 && digest == sha256;
}
