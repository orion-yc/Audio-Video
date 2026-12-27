#include "demodialog.h"
#include "ui_demodialog.h"
#include "room_directory.h"
#include <QPainter>
#include <QScreen>

#include <QIcon>
#include <QPixmap>

namespace {
constexpr int compactHeight = 52 + 96 + 158;

enum class LobbyAction { Join, Create, Rooms };
QIcon lobbyIcon(LobbyAction action)
{
    QPixmap icon(72, 72);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(3, 3);
    painter.setPen(QPen(QColor("#F26368"), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (action == LobbyAction::Rooms) {
        for (int x : {3, 14})
            for (int y : {3, 14})
                painter.drawRoundedRect(QRectF(x, y, 7, 7), 1.5, 1.5);
    } else if (action == LobbyAction::Create) {
        painter.drawRoundedRect(QRectF(3, 3, 18, 18), 4, 4);
        painter.drawLine(7, 12, 17, 12);
        painter.drawLine(12, 7, 12, 17);
    } else {
        painter.drawPolyline(QPolygon({{10, 3}, {20, 3}, {20, 21}, {10, 21}}));
        painter.drawLine(2, 12, 14, 12);
        painter.drawPolyline(QPolygon({{9, 7}, {14, 12}, {9, 17}}));
    }
    painter.end();
    return QIcon(icon);
}
}

demoDialog::demoDialog(QWidget *parent)
    : CustomMoveDialog(parent)
    , ui(new Ui::demoDialog)
    , m_latencyLabel(new LatencyLabel(this))
{
    ui->setupUi(this);

    setWindowTitle("Audio-Video");
    // The dialog owns its height. A queued layout request from the visible
    // directory must not reinstate its minimum after the directory closes.
    ui->verticalLayout->setSizeConstraint(QLayout::SetNoConstraint);
    setMinimumWidth(480);
    resize(540, compactHeight);

    ui->wdg_title->setFixedHeight(52);
    ui->wdg_user->setFixedHeight(96);
    ui->wdg_room->setFixedHeight(158);
    // During a native resize any extra space belongs below the action row.
    ui->verticalLayout_2->setStretch(3, 1);
    ui->verticalLayout_2->addStretch(0);
    ui->horizontalLayout->setContentsMargins(14, 8, 8, 8);
    ui->horizontalLayout_2->setContentsMargins(22, 16, 22, 16);
    ui->horizontalLayout_2->setSpacing(12);
    ui->horizontalLayout_3->setContentsMargins(22, 18, 22, 18);
    ui->horizontalLayout_3->setSpacing(12);

    for (auto *button : {ui->pb_join, ui->pb_create, ui->pb_rooms}) {
        button->setMinimumWidth(120);
        button->setMaximumWidth(150);
        button->setFixedHeight(112);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setIconSize(QSize(30, 30));
    }
    ui->pb_join->setIcon(lobbyIcon(LobbyAction::Join));
    ui->pb_create->setIcon(lobbyIcon(LobbyAction::Create));
    ui->pb_rooms->setIcon(lobbyIcon(LobbyAction::Rooms));
    ui->pb_rooms->setCheckable(true);
    ui->pb_rooms->setEnabled(false);
    ui->pb_rooms->setToolTip("旧版 TCP 服务不支持查看房间，请通过房间号加入");
    connect(ui->pb_rooms, &QToolButton::toggled, this, &demoDialog::toggleRoomDirectory);
    toggleRoomDirectory(false);
    ui->pb_setup->setIcon(QIcon());
    ui->pb_setup->setText("设置");
    ui->pb_setup->setFixedSize(52, 32);
    ui->pb_setup->setToolTip("个人资料和软件更新");
    connect(ui->pb_setup, &QPushButton::clicked, this, &demoDialog::on_pb_icon_clicked);

    ui->horizontalLayout->insertWidget(3, m_latencyLabel);

    this->setWindowFlags(Qt::FramelessWindowHint);
}

RoomDirectory *demoDialog::roomDirectory() const
{
    return ui->wdg_bottom;
}

void demoDialog::enableRoomDirectory()
{
    ui->pb_rooms->setEnabled(true);
    ui->pb_rooms->setToolTip("查看服务器上的所有房间");
    ui->pb_create->setToolTip("已登录的用户可以在房间列表中找到并加入新会议");
}

void demoDialog::collapseRoomDirectory()
{
    ui->pb_rooms->setChecked(false);
}

void demoDialog::toggleRoomDirectory(bool show)
{
    ui->wdg_bottom->setVisible(show);
    setSizeGripEnabled(show);
    if (!show) {
        setFixedHeight(compactHeight);
        resize(width(), compactHeight);
        return;
    }
    setMaximumHeight(QWIDGETSIZE_MAX);
    setMinimumHeight(compactHeight + ui->wdg_bottom->minimumHeight());
    const QRect available = screen()->availableGeometry();
    resize(width(), qMin(640, available.height()));
    if (geometry().bottom() > available.bottom())
        move(x(), qMax(available.top(), available.bottom() - height() + 1));
}

void demoDialog::slot_setLatency(int latencyMs, const QString &source, int sentMs)
{
    m_latencyLabel->setLatency(latencyMs, source, sentMs);
}

demoDialog::~demoDialog()
{
    delete ui;
}

void demoDialog::showEvent(QShowEvent *event)
{
    CustomMoveDialog::showEvent(event);
    Q_EMIT SIG_lobbyShown();
}

void demoDialog::closeEvent(QCloseEvent *event)
{
    // CKernal finishes any outstanding leave before quitting the event loop.
    event->ignore();
    if (QMessageBox::question(this, "提示", "是否关闭") == QMessageBox::Yes)
        Q_EMIT SIG_close();
}

// 最小化
void demoDialog::on_pb_min_clicked()
{
    this->showMinimized();
}

// 关闭
void demoDialog::on_pb_close_clicked()
{
    this->close();
}

// 创建会议
void demoDialog::on_pb_create_clicked()
{
    Q_EMIT SIG_createRoom();
}

// 加入会议
void demoDialog::on_pb_join_clicked()
{
    Q_EMIT SIG_joinRoom();
}

// 设置属性 ui和成员
void demoDialog::slot_setInfo(QString name, int iconid)
{
    m_name = name;
    m_iconid = iconid;

    ui->lb_name->setText(m_name);
    // 资源引用 :/tx/2.png
    ui->pb_icon->setIcon(QIcon(QString(":/tx/%1.png").arg(iconid)));
}

void demoDialog::slot_setAvatarImage(const QImage &avatar)
{
    if (avatar.isNull()) {
        return;
    }
    ui->pb_icon->setIcon(QIcon(QPixmap::fromImage(avatar)));
}


void demoDialog::on_pb_icon_clicked()
{
    // 发送信号
    Q_EMIT SIG_setUser();
}

void demoDialog::slot_setPushButton_enable(bool flag)
{
    Q_EMIT SIG_updatesPaused(!flag);
    ui->wdg_bottom->setJoinEnabled(flag);
    ui->pb_create->setEnabled(flag);
    ui->pb_join->setEnabled(flag);
}

