#include "room_directory.h"
#include "gateway_client.h"

#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

RoomDirectory::RoomDirectory(QWidget *parent)
    : QWidget(parent), m_title(new QLabel(this)), m_message(new QLabel(this)),
      m_table(new QTableWidget(0, 3, this)), m_previous(new QPushButton("上一页", this)),
      m_next(new QPushButton("下一页", this)), m_refresh(new QPushButton("刷新", this))
{
    auto *content = new QVBoxLayout(this);
    content->setContentsMargins(22, 0, 22, 20);
    content->setSpacing(10);
    auto *header = new QHBoxLayout;
    header->setSpacing(8);
    header->addWidget(m_title, 1);
    m_title->setObjectName("lb_roomsTitle");
    m_message->setObjectName("lb_roomsStatus");
    m_message->setAlignment(Qt::AlignCenter);
    m_message->setWordWrap(true);
    m_message->setTextFormat(Qt::PlainText);
    m_previous->setObjectName("pb_roomsPrevious");
    m_next->setObjectName("pb_roomsNext");
    m_refresh->setObjectName("pb_roomsRefresh");
    m_refresh->setToolTip("列表每 15 秒自动刷新一次");
    for (auto *button : {m_previous, m_next, m_refresh}) {
        button->setAutoDefault(false);
        header->addWidget(button);
    }
    content->addLayout(header);
    content->addWidget(m_message, 1);
    content->addWidget(m_table, 1);

    m_table->setObjectName("roomList");
    m_table->setHorizontalHeaderLabels({"房间号", "人数 / 上限", "操作"});
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(46);
    auto *columns = m_table->horizontalHeader();
    columns->setSectionsClickable(false);
    columns->setSectionResizeMode(QHeaderView::Fixed);
    columns->setSectionResizeMode(0, QHeaderView::Stretch);
    columns->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    for (int column : {1, 2})
        m_table->horizontalHeaderItem(column)->setTextAlignment(Qt::AlignCenter);
    m_table->setColumnWidth(1, 110);
    m_table->setColumnWidth(2, 98);
    m_table->setShowGrid(false);
    m_table->setAlternatingRowColors(true);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->setWordWrap(false);

    m_timer.setInterval(15000);
    connect(&m_timer, &QTimer::timeout, this, &RoomDirectory::refresh);
    connect(m_refresh, &QPushButton::clicked, this, &RoomDirectory::refresh);
    connect(m_previous, &QPushButton::clicked, this, [this] {
        m_cursors.removeLast();
        clearPage({});
        refresh();
    });
    connect(m_next, &QPushButton::clicked, this, [this] {
        m_cursors.append(m_nextCursor);
        clearPage({});
        refresh();
    });
}

void RoomDirectory::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_timer.start();
    refresh();
}

void RoomDirectory::hideEvent(QHideEvent *event)
{
    m_timer.stop();
    m_loading = false;
    Q_EMIT requestCancelled();
    m_cursors = {QString()};
    clearPage({});
    QWidget::hideEvent(event);
}

void RoomDirectory::clearPage(const QString &message)
{
    m_table->setRowCount(0);
    m_nextCursor.clear();
    m_message->setText(message);
    updateControls();
}

void RoomDirectory::refresh()
{
    if (m_loading || !m_timer.isActive()) return;
    m_loading = true;
    if (!m_table->rowCount()) m_message->setText("正在获取房间列表…");
    updateControls();
    Q_EMIT pageRequested(m_cursors.last());
}

void RoomDirectory::updateControls()
{
    const bool paged = m_cursors.size() > 1 || !m_nextCursor.isEmpty();
    m_title->setText(paged ? QString("当前房间 · 第 %1 页").arg(m_cursors.size())
                           : QStringLiteral("当前房间"));
    m_previous->setVisible(paged);
    m_next->setVisible(paged);
    m_previous->setEnabled(!m_loading && m_cursors.size() > 1);
    m_next->setEnabled(!m_loading && !m_nextCursor.isEmpty());
    m_refresh->setEnabled(!m_loading);
    m_message->setVisible(!m_table->rowCount());
    m_table->setVisible(m_table->rowCount() > 0);
}

void RoomDirectory::setJoinEnabled(bool enabled)
{
    if (m_canJoin == enabled) return;
    m_canJoin = enabled;
    for (int i = 0; i < m_table->rowCount(); ++i) {
        auto *button = m_table->cellWidget(i, 2);
        button->setEnabled(enabled && button->property("canJoin").toBool());
    }
    if (enabled) refresh();
}

void RoomDirectory::showError(const QString &message)
{
    if (!m_loading) return;
    m_loading = false;
    clearPage(message);
}

void RoomDirectory::setRooms(const QList<RoomSummary> &rooms, const QString &nextCursor)
{
    if (!m_loading) return;
    m_loading = false;
    if (rooms.isEmpty() && m_cursors.size() > 1) {
        // The last room on this page may have closed since navigating here.
        m_cursors = {QString()};
        clearPage({});
        refresh();
        return;
    }
    m_nextCursor = nextCursor;
    m_message->setText("当前暂无房间，点击「创建房间」即可发起会议。");
    m_table->setRowCount(rooms.size());
    for (int i = 0; i < rooms.size(); ++i) {
        const auto &room = rooms.at(i);
        auto *button = qobject_cast<QPushButton *>(m_table->cellWidget(i, 2));
        // Preserve focus and scroll position on a periodic refresh. Never
        // reuse a pressed button for a different room if the list shifts.
        if (!button || m_table->item(i, 0)->text() != room.id) {
            auto *id = new QTableWidgetItem(room.id);
            id->setToolTip(room.id);
            m_table->setItem(i, 0, id);
            auto *occupancy = new QTableWidgetItem;
            occupancy->setTextAlignment(Qt::AlignCenter);
            m_table->setItem(i, 1, occupancy);
            button = new QPushButton;
            button->setObjectName("pb_roomJoin");
            button->setAutoDefault(false);
            button->setAccessibleName(QString("加入房间 %1").arg(room.id));
            m_table->setCellWidget(i, 2, button);
            connect(button, &QPushButton::clicked, this, [this, i, button, id = room.id] {
                if (m_canJoin && m_timer.isActive() && button == m_table->cellWidget(i, 2))
                    Q_EMIT joinRequested(id);
            });
        }
        m_table->item(i, 1)->setText(QString("%1 / %2").arg(room.memberCount).arg(room.capacity));
        const bool full = room.memberCount >= room.capacity && !room.joined;
        button->setProperty("canJoin", !full);
        button->setEnabled(m_canJoin && !full);
        if (room.joined) button->setText(m_canJoin ? "重新加入" : "已加入");
        else button->setText(full ? "已满" : "加入");
    }
    updateControls();
}
