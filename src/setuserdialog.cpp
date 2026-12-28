#include "setuserdialog.h"
#include "ui_setuserdialog.h"

#include "packdef.h"
#include "release_updater.h"

#include <QBuffer>
#include <QComboBox>
#include <QFileDialog>
#include <QImageReader>
#include <QMessageBox>
#include <QPixmap>
#include <QShowEvent>

namespace {
constexpr int kBuiltInAvatarCount = 36;
constexpr int kAvatarEdge = 256;
}

SetUserDialog::SetUserDialog(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::SetUserDialog),
    m_iconid(0)
{
    ui->setupUi(this);

    setStyleSheet(QStringLiteral(
        "QLabel#lb_profileTitle, QLabel#lb_updateTitle { font-size: 16px; font-weight: 600; }"
        "QFrame#updatePanel { background: #181B20; border: 1px solid #343941; border-radius: 8px; }"
        "QLabel#lb_updateVersion { color: #BEC4CC; }"
        "QLabel#lb_updateStatus { color: #A5ACB5; }"));
    for (int i = 0; i < kBuiltInAvatarCount; ++i) {
        ui->cbx_icon->addItem(QIcon(QString(":/tx/%1.png").arg(i)), QString("头像 %1").arg(i + 1));
    }

    m_updates = new ReleaseUpdater(ui->pb_update, ui->lb_updateVersion,
                                   ui->lb_updateStatus, ui->cb_autoUpdate);
    connect(m_updates, &ReleaseUpdater::installStarted, this, &SetUserDialog::installStarted);
}

SetUserDialog::~SetUserDialog()
{
    delete ui;
}

void SetUserDialog::beginUserSession(int iconid, const QString &name)
{
    // Settings can open before the new account's profile request completes.
    m_iconid = qBound(0, iconid, kBuiltInAvatarCount - 1);
    m_name = name;
    m_feeling.clear();
    m_savedAvatar = {};
    resetDraft();
}

void SetUserDialog::showEvent(QShowEvent *event)
{
    // Reopen on the last confirmed profile, even after cancelling a selection.
    if (!event->spontaneous()) resetDraft();
    QDialog::showEvent(event);
}

void SetUserDialog::resetDraft()
{
    m_newAvatarData.clear();
    refreshAvatarPicker(false);
    ui->le_name->setText(m_name);
    ui->le_feeling->setText(m_feeling);
}

void SetUserDialog::checkForUpdatesOnShow()
{
    m_updates->checkOnShow();
}

void SetUserDialog::setUpdatesPaused(bool paused)
{
    m_updates->setPaused(paused);
}

void SetUserDialog::on_pb_commit_clicked()
{
    const bool custom = ui->cbx_icon->currentIndex() == kBuiltInAvatarCount;
    const int iconid = custom ? m_iconid : ui->cbx_icon->currentIndex();
    // Empty bytes only mean "delete" when leaving an existing custom avatar.
    const QByteArray data = custom ? m_newAvatarData : QByteArray();
    const bool avatarChanged = custom ? !data.isEmpty() : !m_savedAvatar.isNull();
    const QString name = ui->le_name->text();
    const QString feeling = ui->le_feeling->text();

    if (m_iconid == iconid && m_name == name && m_feeling == feeling && !avatarChanged) {
        return;
    }

    if (name.isEmpty() || name.length() > 20) {
        QMessageBox::about(this, "提示", "昵称非法");
        return;
    }

    if (feeling.length() > 20) {
        QMessageBox::about(this, "提示", "签名非法");
        return;
    }

    hide();
    resetDraft();
    Q_EMIT SIG_userSetCommit(iconid, name, feeling, data, avatarChanged);
}

void SetUserDialog::on_pb_clear_clicked()
{
    ui->le_feeling->clear();
    ui->le_name->clear();
}

void SetUserDialog::slot_setInfo(int iconid, QString name, QString feeling)
{
    const bool editingAvatar = hasAvatarDraft();
    m_iconid = qBound(0, iconid, kBuiltInAvatarCount - 1);
    m_name = name;
    m_feeling = feeling;
    if (!editingAvatar && m_savedAvatar.isNull()) ui->cbx_icon->setCurrentIndex(m_iconid);
    if (!ui->le_feeling->isModified()) ui->le_feeling->setText(m_feeling);
    if (!ui->le_name->isModified()) ui->le_name->setText(m_name);
}

QByteArray SetUserDialog::encodeAvatar(const QImage &avatar) const
{
    if (avatar.isNull()) {
        return QByteArray();
    }

    const QImage scaled = avatar.scaled(kAvatarEdge, kAvatarEdge,
                                        Qt::KeepAspectRatioByExpanding,
                                        Qt::SmoothTransformation);
    const QRect crop((scaled.width() - kAvatarEdge) / 2,
                     (scaled.height() - kAvatarEdge) / 2,
                     kAvatarEdge, kAvatarEdge);
    const QImage square = scaled.copy(crop).convertToFormat(QImage::Format_RGB32);

    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    if (!square.save(&buffer, "JPG", 86) || data.size() > DEF_AVATAR_IMAGE_MAX_SIZE) {
        return QByteArray();
    }
    return data;
}

bool SetUserDialog::hasAvatarDraft() const
{
    const int savedIndex = m_savedAvatar.isNull() ? m_iconid : kBuiltInAvatarCount;
    return !m_newAvatarData.isEmpty() || ui->cbx_icon->currentIndex() != savedIndex;
}

void SetUserDialog::refreshAvatarPicker(bool keepSelection)
{
    auto *picker = ui->cbx_icon;
    const int selected = picker->currentIndex();
    const bool pending = !m_newAvatarData.isEmpty();
    // Preview the exact square JPEG that will be uploaded. Never re-encode a download.
    const QImage avatar = pending ? QImage::fromData(m_newAvatarData, "JPG") : m_savedAvatar;
    if (avatar.isNull()) {
        if (picker->count() > kBuiltInAvatarCount) picker->removeItem(kBuiltInAvatarCount);
    } else {
        const QIcon icon(QPixmap::fromImage(avatar));
        const QString label = pending ? QStringLiteral("待保存") : QStringLiteral("已上传");
        if (picker->count() == kBuiltInAvatarCount) picker->addItem(icon, label);
        else {
            picker->setItemIcon(kBuiltInAvatarCount, icon);
            picker->setItemText(kBuiltInAvatarCount, label);
        }
    }
    const int current = avatar.isNull() ? m_iconid : kBuiltInAvatarCount;
    picker->setCurrentIndex(keepSelection && selected < picker->count() ? selected : current);
}

void SetUserDialog::on_pb_uploadAvatar_clicked()
{
    const QString path = QFileDialog::getOpenFileName(
        this, "选择头像", QString(), "图片文件 (*.jpg *.jpeg *.png *.bmp)");
    if (path.isEmpty()) {
        return;
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage avatar = reader.read();
    if (avatar.isNull()) {
        QMessageBox::warning(this, "提示", "无法读取该图片，请选择 JPG、PNG 或 BMP 图片");
        return;
    }
    const QByteArray data = encodeAvatar(avatar);
    if (data.isEmpty()) {
        QMessageBox::warning(this, "提示", "头像处理失败，请选择一张 JPG、PNG 或 BMP 图片");
        return;
    }
    m_newAvatarData = data;
    refreshAvatarPicker(false);
}

void SetUserDialog::slot_setAvatarImage(const QImage &avatar)
{
    const bool keepSelection = hasAvatarDraft();
    m_savedAvatar = avatar;
    refreshAvatarPicker(keepSelection);
}
