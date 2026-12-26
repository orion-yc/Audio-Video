#pragma once

#include <QStringList>
#include <QTimer>
#include <QWidget>

class QLabel;
class QPushButton;
class QTableWidget;
struct RoomSummary;

// Only a visible directory polls the gateway. Each page uses the last room
// ID of the preceding page, so closing a room doesn't shift the cursor.
class RoomDirectory final : public QWidget
{
    Q_OBJECT
public:
    explicit RoomDirectory(QWidget *parent = nullptr);
    void setJoinEnabled(bool enabled);
    void setRooms(const QList<RoomSummary> &rooms, const QString &nextCursor);
    void showError(const QString &message);
    void refresh();

signals:
    void pageRequested(QString cursor);
    void requestCancelled();
    void joinRequested(QString id);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void updateControls();
    void clearPage(const QString &message);

    QLabel *m_title;
    QLabel *m_message;
    QTableWidget *m_table;
    QPushButton *m_previous;
    QPushButton *m_next;
    QPushButton *m_refresh;
    QTimer m_timer;
    QStringList m_cursors{QString()};
    QString m_nextCursor;
    bool m_loading = false;
    bool m_canJoin = true;
};
