#pragma once
#include <QObject>
#include <QNetworkAccessManager>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QUrl>
#include <QTimer>
#include <QWebSocket>
#include <QSet>
#include <QVariantMap>
#include <functional>

struct RoomSummary {
    QString id;
    int memberCount = 0;
    int capacity = 0;
    bool joined = false;
};
Q_DECLARE_METATYPE(RoomSummary)

// HTTPS control plane. Session JWTs stay in memory and are never written to config.ini.
class GatewayClient : public QObject {
    Q_OBJECT
public:
    explicit GatewayClient(QObject *parent = nullptr);
    void setBaseUrl(const QUrl &url);
    QUrl baseUrl() const { return m_base; }
    bool authenticated() const { return !m_token.isEmpty(); }
    QString roomId() const { return m_room; }
    qint64 userId() const { return m_userId; }
    void login(const QString &telephone, const QString &password);
    void registerUser(const QString &telephone, const QString &password, const QString &name);
    void profile();
    void updateProfile(const QString &name, int icon, const QString &feeling);
    void uploadAvatar(const QByteArray &jpeg);
    void fetchAvatar(qint64 userId);
    void listRooms(const QString &cursor = {});
    void cancelRoomList();
    void createRoom();
    void joinRoom(const QString &id);
    void refreshRoomMembers();
    void cancelRoomRequest();
    void leaveRoom();
    bool leavePending() const { return m_leaveReply != nullptr; }
    void sendChat(const QString &message);
    void logout();
    void ping();
signals:
    void loggedIn(qint64 id, QString name);
    void registered();
    void profileReceived(QJsonObject profile);
    void profileSaved();
    void avatarReceived(qint64 id, QByteArray jpeg);
    void avatarSaved();
    void roomsReceived(QList<RoomSummary> rooms, QString nextCursor);
    void roomJoined(QString id, QString liveKitToken);
    void roomMembersReceived(QString roomId, QMap<int, QString> members);
    void roomLeft();
    void chatReceived(qint64 sender, QString message);
    void chatSent(QString message);
    void failed(QString operation, QString message);
    void sessionExpired();
    void latencyMeasured(int ms, int sentMs);
    void requestDiagnostic(QVariantMap fields);
private:
    using Result = std::function<void(int, QByteArray)>;
    void request(const QByteArray &method, const QString &path, const QByteArray &body,
                 const QString &operation, Result done, bool authorized = true,
                 const QByteArray &contentType = "application/json", int attempt = 0);
    void openChat();
    QWebSocket *m_chat = nullptr;
    QTimer m_chatRetry;
    QNetworkReply *m_roomReply = nullptr;
    QNetworkReply *m_membersReply = nullptr;
    QNetworkReply *m_leaveReply = nullptr;
    quint64 m_roomGeneration = 0;
    QNetworkReply *m_roomListReply = nullptr;
    quint64 m_roomListGeneration = 0;
    quint64 m_avatarVersion = 0;
    QNetworkAccessManager m_http;
    QNetworkAccessManager m_healthHttp;
    QSet<QNetworkReply *> m_requests;
    bool m_healthPending = false;
    QUrl m_base { "https://video.onnotify.top" };
    QByteArray m_token;
    QString m_room;
    qint64 m_userId = 0;
    quint64 m_epoch = 0;
};
