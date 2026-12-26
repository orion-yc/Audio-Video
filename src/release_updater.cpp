#include "release_updater.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
constexpr int MaxMetadata = 1024 * 1024;
QNetworkRequest requestFor(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      "Audio-Video/" + QCoreApplication::applicationVersion());
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    return request;
}
}

ReleaseUpdater::ReleaseUpdater(QToolButton *button, QWidget *panel)
    : QObject(panel), m_button(button), m_status(new QLabel(panel)),
      m_automatic(new QCheckBox("每天自动检查 GitHub 稳定版", panel)),
      m_settings(QSettings::IniFormat, QSettings::UserScope, "Audio-Video", "Updates")
{
    const QDir app(QCoreApplication::applicationDirPath());
    m_portable = !app.exists("unins000.exe") || !app.exists("unins000.dat");
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(24, 12, 24, 18);
    layout->addStretch();
    auto *version = new QLabel(QString("Audio-Video %1 · %2")
        .arg(QCoreApplication::applicationVersion(), m_portable ? "便携版" : "安装版"), panel);
    layout->addWidget(version);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    layout->addWidget(m_automatic);
    m_automatic->setChecked(m_settings.value("automatic", true).toBool());
    connect(m_automatic, &QCheckBox::toggled, this, [this](bool enabled) {
        m_settings.setValue("automatic", enabled);
        if (enabled) checkOnShow();
    });
    resetButton();
    connect(m_button, &QToolButton::clicked, this, [this] {
        if (m_reply) cancel();
        else if (m_update.bytes) download();
        else check(false);
    });
}

ReleaseUpdater::~ReleaseUpdater()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
    }
}

void ReleaseUpdater::checkOnShow()
{
    const auto last = m_settings.value("lastCheck", 0).toLongLong();
    const auto elapsed = QDateTime::currentSecsSinceEpoch() - last;
    if (!m_automatic->isChecked() || (elapsed >= 0 && elapsed < 86400)
        || QCoreApplication::applicationVersion().isEmpty()) return;
    check(true);
}

void ReleaseUpdater::setPaused(bool paused)
{
    m_paused = paused;
    m_button->setEnabled(!paused);
    if (paused && m_reply) cancel();
}

void ReleaseUpdater::resetButton()
{
    m_button->setText(m_update.bytes ? QString("下载 %1").arg(m_update.version) : QStringLiteral("检查更新"));
}

void ReleaseUpdater::cancel()
{
    auto *reply = m_reply;
    m_reply = nullptr;
    if (reply) reply->abort();
    if (m_file.isOpen()) {
        m_file.cancelWriting();
        m_file.commit();
    }
    resetButton();
    m_status->setText("更新已取消");
}

void ReleaseUpdater::check(bool automatic)
{
    if (m_reply || m_paused || m_update.bytes) return;
    auto request = requestFor(QUrl("https://api.github.com/repos/orion-yc/Audio-Video/releases/latest"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    auto *reply = m_reply = m_network.get(request);
    m_button->setText("取消检查");
    m_status->setText("正在查询 GitHub Release…");
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > MaxMetadata) reply->abort();
    });
    QTimer::singleShot(20000, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply, automatic] {
        reply->deleteLater();
        if (m_reply != reply) return;
        m_reply = nullptr;
        auto result = ReleaseUpdate::Invalid;
        if (reply->error() == QNetworkReply::NoError &&
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200 &&
            reply->bytesAvailable() <= MaxMetadata) {
            result = ReleaseUpdate::parse(reply->readAll(), QCoreApplication::applicationVersion(),
                                          m_portable, m_update);
        }
        resetButton();
        if (result == ReleaseUpdate::Invalid) {
            m_status->setText(automatic ? "暂时无法检查更新" : "无法获取有效的 GitHub 发布信息，请稍后重试。");
            return;
        }
        m_settings.setValue("lastCheck", QDateTime::currentSecsSinceEpoch());
        m_status->setText(result == ReleaseUpdate::Available
            ? QString("发现新版本 %1 · %2 MiB，点击下载并校验").arg(m_update.version)
                    .arg(double(m_update.bytes) / (1024 * 1024), 0, 'f', 1)
            : QStringLiteral("已是最新稳定版"));
    });
}

void ReleaseUpdater::download()
{
    if (m_paused || m_reply || !m_update.bytes) return;
    const auto base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QDir folder(base + "/updates");
    if (base.isEmpty() || !folder.mkpath(".")) {
        m_status->setText("无法创建更新目录，请检查磁盘空间和写入权限。");
        return;
    }
    m_file.setFileName(folder.filePath(m_update.filename));
    // QSaveFile keeps partial downloads invisible, even after cancellation.
    if (!m_file.open(QIODevice::WriteOnly)) {
        m_status->setText("无法写入更新文件，请检查磁盘空间和写入权限。");
        return;
    }
    auto request = requestFor(m_update.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    request.setMaximumRedirectsAllowed(3);
    m_hash.reset();
    m_button->setText("取消下载");
    m_status->setText("正在连接 GitHub…");
    auto *reply = m_reply = m_network.get(request);
    reply->setReadBufferSize(256 * 1024);
    connect(reply, &QNetworkReply::redirected, reply, [reply](const QUrl &url) {
        if (ReleaseUpdate::allowedRedirect(url)) reply->redirectAllowed();
        else reply->abort();
    });
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (reply != m_reply || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        const QByteArray chunk = reply->readAll();
        if (m_file.pos() + chunk.size() > m_update.bytes || m_file.write(chunk) != chunk.size()) {
            reply->abort();
            return;
        }
        m_hash.addData(chunk);
        m_status->setText(QString("正在下载 %1 · %2%").arg(m_update.version)
                          .arg(m_file.pos() * 100 / m_update.bytes));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply != m_reply) return;
        m_reply = nullptr;
        if (reply->error() != QNetworkReply::NoError ||
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 ||
            !m_update.matches(m_file.pos(), m_hash.result()) || !m_file.commit()) {
            cancel();
            m_update = {};
            resetButton();
            m_status->setText("下载或 SHA-256 校验失败，未应用更新。请重新检查。");
            return;
        }
        finishDownload();
    });
}

void ReleaseUpdater::finishDownload()
{
    resetButton();
    const auto path = m_file.fileName();
    const auto folder = QFileInfo(path).absolutePath();
    m_status->setText(QString("校验通过，已保存到 %1").arg(QDir::toNativeSeparators(path)));
    if (m_paused || !m_button->isVisible()) return;
    if (!m_portable && QMessageBox::question(m_button, "更新 Audio-Video",
            QString("版本 %1 已通过 SHA-256 校验。现在退出并启动安装程序吗？").arg(m_update.version),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
        // The user may have left the confirmation dialog open. Recheck the
        // bytes on disk before launching any executable.
        if (m_paused || !m_button->isVisible()) return;
        QFile installer(path);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!installer.open(QIODevice::ReadOnly) || !hash.addData(&installer)
            || !m_update.matches(installer.size(), hash.result())) {
            m_status->setText("安装程序已更改，请重新下载。");
            return;
        }
        if (QProcess::startDetached(path, {}, folder)) {
            Q_EMIT installStarted();
            return;
        }
        m_status->setText("无法启动安装程序，请检查下载目录。");
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
