#include "gateway_client.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <cstdlib>
#include <functional>

namespace {
void waitMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
bool waitFor(const std::function<bool()> &condition, int timeout = 3000) {
    QElapsedTimer clock;
    clock.start();
    while (!condition() && clock.elapsed() < timeout) waitMs(10);
    return condition();
}
void respond(QTcpSocket *socket, int status, const QByteArray &body) {
    socket->write("HTTP/1.1 " + QByteArray::number(status) + " Response\r\nContent-Type: application/json\r\nContent-Length: "
                  + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    socket->disconnectFromHost();
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral("12.34.56"));
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    QFile report(QCoreApplication::applicationDirPath() + "/results.txt");
    if (!report.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 2;
    auto check = [&](bool ok, const char *label) {
        report.write(ok ? "PASS " : "FAIL ");
        report.write(label); report.write("\n"); report.flush();
        if (!ok) std::_Exit(1);
    };
    QTcpServer server;
    check(server.listen(QHostAddress::LocalHost), "local gateway listening");
    GatewayClient gateway;
    gateway.setBaseUrl(QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort())));
    std::function<void(QTcpSocket *, const QByteArray &)> handler;
    int logins = 0, registrations = 0, healthRequests = 0, failures = 0, loggedIn = 0;
    bool reportedVersion = false;
    QString lastFailure;
    QList<int> latency;
    QList<QVariantMap> diagnostics;
    QObject::connect(&gateway, &GatewayClient::failed, &app, [&](const QString &, const QString &detail) {
        ++failures; lastFailure = detail;
    });
    QObject::connect(&gateway, &GatewayClient::loggedIn, &app, [&] { ++loggedIn; });
    QObject::connect(&gateway, &GatewayClient::latencyMeasured, &app, [&](int ms) { latency.append(ms); });
    QObject::connect(&gateway, &GatewayClient::requestDiagnostic, &app,
                     [&](const QVariantMap &fields) { diagnostics.append(fields); });
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (auto *socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                QByteArray bytes = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", bytes);
                const int headersEnd = bytes.indexOf("\r\n\r\n");
                if (headersEnd < 0 || socket->property("handled").toBool()) return;
                int length = 0;
                for (const auto &line : bytes.left(headersEnd).split('\n'))
                    if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
                if (bytes.size() < headersEnd + 4 + length) return;
                socket->setProperty("handled", true);
                const QByteArray path = bytes.left(bytes.indexOf('\r')).split(' ').value(1);
                if (path == "/v1/auth/login") {
                    ++logins;
                    reportedVersion = bytes.toLower().contains("\r\nuser-agent: audio-video/12.34.56 qt\r\n");
                }
                if (path == "/v1/auth/register") ++registrations;
                if (path == "/healthz") ++healthRequests;
                if (path == "/v1/me/profile") respond(socket, 200, "{\"id\":7,\"name\":\"test\"}");
                else handler(socket, path);
            });
        }
    });
    const QByteArray success = "{\"token\":\"test-session-secret\",\"user\":{\"id\":7,\"name\":\"test\"}}";
    handler = [&](QTcpSocket *s, const QByteArray &) {
        respond(s, logins == 1 ? 520 : 200, logins == 1 ? QByteArray("{}") : success);
    };
    gateway.login("test-phone", "test-password-secret");
    check(waitFor([&] { return loggedIn == 1; }) && logins == 2 && failures == 0,
          "transient login 520 is retried once and succeeds");
    check(reportedVersion, "gateway requests report the application version");
    {
        QPointer<QTcpSocket> self, other;
        QList<QByteArray> mine, theirs;
        const auto avatars = QObject::connect(&gateway, &GatewayClient::avatarReceived, &app,
                [&](qint64 id, const QByteArray &data) { (id == 7 ? mine : theirs).append(data); });
        handler = [&](QTcpSocket *socket, const QByteArray &path) {
            if (path == "/v1/users/7/avatar") self = socket;
            else if (path == "/v1/users/12/avatar") other = socket;
            else if (path == "/v1/me/avatar") respond(socket, 204, {});
            else respond(socket, 404, {});
        };
        gateway.fetchAvatar(7);
        gateway.fetchAvatar(12);
        check(waitFor([&] { return self && other; }), "both avatar downloads are pending");
        gateway.uploadAvatar("new-photo");
        check(waitFor([&] { return mine.size() == 1; }) && mine.first() == "new-photo",
              "a successful upload returns the new avatar immediately");
        respond(self, 200, "old-photo");
        respond(other, 200, "other-photo");
        check(waitFor([&] { return !theirs.isEmpty(); }) && theirs.first() == "other-photo",
              "changing my photo does not discard another member's download");
        gateway.uploadAvatar({});
        check(waitFor([&] { return mine.size() >= 2; }) && mine.size() == 2 && mine.last().isEmpty(),
              "a stale download cannot override the upload or built-in selection");
        QObject::disconnect(avatars);
    }
    int rooms = 0, joined = 0;
    QObject::connect(&gateway, &GatewayClient::roomJoined, &app, [&] { ++joined; });
    handler = [&](QTcpSocket *s, const QByteArray &path) {
        if (path == "/v1/rooms") {
            ++rooms;
            QTimer::singleShot(200, s, [s] { respond(s, 401, "{}"); });
        } else if (path == "/v1/rooms/fresh/join") {
            respond(s, 200, R"({"room_id":"fresh","token":"media-token"})");
        } else {
            respond(s, 404, "{}");
        }
    };
    gateway.createRoom();
    check(waitFor([&] { return rooms == 1; }), "room creation in flight");
    gateway.cancelRoomRequest();
    gateway.joinRoom("fresh");
    check(waitFor([&] { return joined == 1; }), "join succeeds after cancelled creation");
    waitMs(350);
    check(gateway.authenticated() && gateway.roomId() == "fresh" && failures == 0 && rooms == 1,
          "cancelled room request cannot expire session or interfere with next room");
    int memberRequests = 0, snapshots = 0;
    const QByteArray roster = R"([{"ID":7,"Identity":"user-7","Name":"Test"},{"ID":12,"Identity":"user-12","Name":"Guest"}])";
    QObject::connect(&gateway, &GatewayClient::roomMembersReceived, &app,
                     [&](const QString &id, const QMap<int, QString> &members) {
        ++snapshots;
        check(id == "fresh" && members.size() == 2 && members.value(12) == "Guest",
              "member list contains both accounts before any LiveKit events");
    });
    handler = [&](QTcpSocket *s, const QByteArray &path) {
        if (path != "/v1/rooms/fresh/members") { respond(s, 404, "{}"); return; }
        ++memberRequests;
        const auto bytes = s->property("request").toByteArray();
        check(bytes.startsWith("GET ") && bytes.toLower().contains("authorization: bearer test-session-secret"),
              "room members use authenticated GET for the joined room");
        if (memberRequests == 1) respond(s, 200, roster);
        else QTimer::singleShot(150, s, [s] { respond(s, 401, "{}"); });
    };
    gateway.refreshRoomMembers();
    gateway.refreshRoomMembers();
    check(waitFor([&] { return snapshots == 1; }) && memberRequests == 1,
          "concurrent room member refreshes share one request");
    gateway.refreshRoomMembers();
    check(waitFor([&] { return memberRequests == 2; }), "member refresh in flight before leave");
    int leaves = 0;
    QObject::connect(&gateway, &GatewayClient::roomLeft, &app, [&] { ++leaves; });
    handler = [&](QTcpSocket *s, const QByteArray &path) {
        if (path == "/v1/rooms/fresh/leave")
            QTimer::singleShot(60, s, [s] { respond(s, 204, {}); });
        else
            respond(s, 404, "{}");
    };
    gateway.leaveRoom();
    check(gateway.leavePending() && gateway.roomId().isEmpty(), "pending leave survives clearing local room");
    check(waitFor([&] { return leaves == 1; }) && !gateway.leavePending(), "gateway confirms leave before exit");
    gateway.refreshRoomMembers();
    waitMs(180);
    check(snapshots == 1 && failures == 0 && gateway.authenticated() && memberRequests == 2,
          "leaving cancels an old member response before it can expire the session");
    gateway.logout();

    int before = logins;
    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 401, "{\"error\":\"invalid credentials\"}"); };
    gateway.login("test-phone", "test-password-secret");
    check(waitFor([&] { return failures == 1; }), "invalid credentials reported");
    waitMs(350);
    check(logins == before + 1 && lastFailure.contains(QString::fromUtf8("手机号或密码")),
          "invalid credentials are localized and never retried");

    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 503, "{}"); };
    gateway.registerUser("test-phone", "test-password-secret", "test");
    check(waitFor([&] { return failures == 2; }), "registration server failure reported");
    waitMs(350);
    check(registrations == 1, "registration mutations are never replayed");

    before = logins;
    gateway.login("test-phone", "test-password-secret");
    check(waitFor([&] { return logins == before + 1; }), "login reaches transient failure");
    waitMs(60);
    gateway.logout();
    waitMs(350);
    check(logins == before + 1 && failures == 2, "logout cancels a scheduled login retry");

    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 520, "{}"); };
    int initialLatency = latency.size();
    gateway.ping();
    check(waitFor([&] { return latency.size() > initialLatency; }) && latency.last() == -2,
          "failed health request is unavailable, never a numeric latency");

    int initialHealth = healthRequests;
    initialLatency = latency.size();
    handler = [&](QTcpSocket *s, const QByteArray &) {
        // Continual bytes avoid Qt's inactivity timeout; the absolute deadline must still fire.
        s->write("HTTP/1.1 200 OK\r\nContent-Length: 10000\r\n\r\n");
        auto *trickle = new QTimer(s);
        QObject::connect(trickle, &QTimer::timeout, s, [s] { s->write(" "); });
        trickle->start(200);
    };
    gateway.ping(); gateway.ping(); gateway.ping();
    check(waitFor([&] { return healthRequests == initialHealth + 1; }), "health request begins");
    check(waitFor([&] { return latency.size() > initialLatency; }, 5000)
          && latency.last() == -2 && healthRequests == initialHealth + 1,
          "health probes do not overlap and slow trickle hits absolute deadline");

    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 200, "{\"status\":\"ok\"}"); };
    initialLatency = latency.size();
    gateway.ping();
    check(waitFor([&] { return latency.size() > initialLatency; }) && latency.last() >= 0,
          "health probe recovers after timeout");

    before = logins;
    handler = [&](QTcpSocket *s, const QByteArray &) {
        if (logins > before + 1) respond(s, 200, success);
    };
    gateway.login("test-phone", "test-password-secret");
    check(waitFor([&] { return loggedIn == 2; }, 18000) && logins == before + 2,
          "stalled login times out then retries successfully within total deadline");

    // Exercise the two independent deadlines concurrently so the complete
    // suite still fits within the Windows runner's 45-second limit.
    GatewayClient stalledLogin;
    stalledLogin.setBaseUrl(gateway.baseUrl());
    int stalledFailures = 0;
    QString loginError;
    QObject::connect(&stalledLogin, &GatewayClient::failed, &app,
                     [&](const QString &, const QString &error) { ++stalledFailures; loginError = error; });
    before = logins;
    int initialFailure = failures;
    handler = [&](QTcpSocket *, const QByteArray &) {};
    gateway.listRooms();
    stalledLogin.login("test-phone", "test-password-secret");
    check(waitFor([&] { return stalledFailures > 0; }, 18000) && logins == before + 2 && stalledFailures == 1,
          "two stalled login attempts terminate with one failure");
    check(loginError.contains(QString::fromUtf8("超时")), "timeout error explains gateway and retry");
    check(failures == initialFailure + 1 && lastFailure.contains(QString::fromUtf8("超时"))
          && gateway.authenticated(), "stalled directory times out without logging out");
    gateway.logout();

    before = logins;
    handler = [&](QTcpSocket *s, const QByteArray &) {
        QTimer::singleShot(200, s, [s, success] { respond(s, 200, success); });
    };
    gateway.login("test-phone", "test-password-secret");
    check(waitFor([&] { return logins == before + 1; }), "cancellable login is in flight");
    gateway.logout();
    waitMs(350);
    check(loggedIn == 2 && !gateway.authenticated(), "cancelled request cannot authenticate late");

    int pages = 0, expired = 0, requests = 0;
    QString cursor, lastOperation;
    QList<RoomSummary> summaries;
    QObject::connect(&gateway, &GatewayClient::roomsReceived, &app,
                     [&](const QList<RoomSummary> &items, const QString &next) {
        ++pages;
        summaries = items;
        cursor = next;
    });
    QObject::connect(&gateway, &GatewayClient::sessionExpired, &app, [&] { ++expired; });
    QObject::connect(&gateway, &GatewayClient::failed, &app,
                     [&](const QString &operation, const QString &) { lastOperation = operation; });
    initialFailure = failures;
    gateway.listRooms();
    ++initialFailure;
    check(failures == initialFailure && lastOperation == "rooms",
          "room directory requires a login");
    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 200, success); };
    gateway.login("test-phone", "test-password-secret");
    check(waitFor([&] { return gateway.authenticated(); }), "room directory session ready");

    const QByteArray firstPage = R"({"rooms":[{"room_id":"room-a","member_count":1,"capacity":6,"joined":false},{"room_id":"room-b","member_count":2,"capacity":2,"joined":true}],"next_cursor":"room-b"})";
    const QByteArray emptyPage = R"({"rooms":[],"next_cursor":""})";
    handler = [&](QTcpSocket *s, const QByteArray &path) {
        ++requests;
        const auto bytes = s->property("request").toByteArray();
        check(bytes.startsWith("GET ") && bytes.toLower().contains("authorization: bearer test-session-secret"),
              "room directory uses authenticated GET");
        check(path == (requests == 1 ? "/v1/rooms" : "/v1/rooms?cursor=room-b"),
              "cursor is sent as a query parameter");
        respond(s, 200, requests == 1 ? firstPage : emptyPage);
    };
    gateway.listRooms();
    check(waitFor([&] { return pages == 1; }) && cursor == "room-b" && summaries.size() == 2
          && summaries[0].id == "room-a" && !summaries[0].joined && summaries[0].memberCount == 1
          && summaries[1].joined && summaries[1].capacity == 2 && gateway.roomId().isEmpty(),
          "room summaries include occupancy without joining a room");
    gateway.listRooms(cursor);
    check(waitFor([&] { return pages == 2; }) && cursor.isEmpty() && summaries.isEmpty(),
          "an empty directory is a valid response");
    gateway.listRooms("../bad?cursor=room-a");
    ++initialFailure;
    check(failures == initialFailure && requests == 2, "reject unsafe cursor locally");

    auto expectDirectoryFailure = [&](const QByteArray &body, int code, const char *label) {
        handler = [=](QTcpSocket *s, const QByteArray &) { respond(s, code, body); };
        gateway.listRooms();
        ++initialFailure;
        check(waitFor([&] { return failures == initialFailure; }) && lastOperation == "rooms"
              && pages == 2 && gateway.authenticated(), label);
    };
    expectDirectoryFailure("{}", 404, "older gateway preserves manual room entry");
    check(lastFailure.contains(QString::fromUtf8("房间号")), "legacy gateway explains fallback");
    expectDirectoryFailure("{}", 200, "missing directory data is not an empty list");
    expectDirectoryFailure(QByteArray(firstPage).replace("room-a", "../bad"), 200, "reject unsafe room path");
    expectDirectoryFailure(QByteArray(firstPage).replace("room-a", "room-b"), 200, "reject duplicate rooms");
    expectDirectoryFailure(QByteArray(firstPage).replace("false", "0"), 200, "reject non-boolean membership");
    expectDirectoryFailure(QByteArray(firstPage).replace(R"(capacity":6)", R"(capacity":0)"), 200, "reject invalid capacity");
    expectDirectoryFailure(QByteArray(firstPage).replace(R"(member_count":1)", R"(member_count":0)"), 200, "reject empty active room");
    expectDirectoryFailure(QByteArray(firstPage).replace(R"(cursor":"room-b)", R"(cursor":"room-a)"), 200, "reject inconsistent next cursor");
    expectDirectoryFailure(QByteArray(70000, ' ') + emptyPage, 200, "bound the directory response size");

    int delayed = 0;
    handler = [&](QTcpSocket *s, const QByteArray &) {
        ++delayed;
        QTimer::singleShot(180, s, [s] { respond(s, 401, "{}"); });
    };
    gateway.listRooms();
    check(waitFor([&] { return delayed == 1; }), "pending directory can be cancelled");
    gateway.cancelRoomList();
    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 200, emptyPage); };
    gateway.listRooms();
    check(waitFor([&] { return pages == 3; }), "refresh succeeds after cancellation");
    waitMs(250);
    check(gateway.authenticated() && !expired && failures == initialFailure,
          "cancelled room list cannot expire the session");
    handler = [&](QTcpSocket *s, const QByteArray &) {
        ++delayed;
        QTimer::singleShot(180, s, [&, s] { respond(s, 200, firstPage); });
    };
    gateway.listRooms();
    check(waitFor([&] { return delayed == 2; }), "directory in flight at logout");
    gateway.logout();
    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 200, success); };
    gateway.login("new-account", "test-password-secret");
    check(waitFor([&] { return gateway.authenticated(); }), "new account signed in");
    waitMs(250);
    check(pages == 3 && failures == initialFailure, "logout discards the previous account's directory");
    handler = [&](QTcpSocket *s, const QByteArray &path) {
        if (path == "/v1/rooms") respond(s, 201, R"({"room_id":"created","token":"media-token"})");
        else respond(s, 404, "{}");
    };
    gateway.createRoom();
    check(waitFor([&] { return gateway.roomId() == "created"; }), "created room ready for member validation");
    auto rejectMembers = [&](const QByteArray &body, const char *label) {
        handler = [body](QTcpSocket *s, const QByteArray &path) {
            if (path == "/v1/rooms/created/members") respond(s, 200, body);
            else respond(s, 404, "{}");
        };
        gateway.refreshRoomMembers();
        ++initialFailure;
        check(waitFor([&] { return failures == initialFailure; }) && lastOperation == "members"
              && snapshots == 1 && gateway.authenticated(), label);
    };
    rejectMembers("[]", "empty roster cannot erase members");
    rejectMembers(R"([{"ID":12,"Identity":"user-12","Name":"Guest"}])", "roster must include the current account");
    rejectMembers(QByteArray(roster).replace("user-12", "user-17"), "reject a mismatched member identity");
    rejectMembers(QByteArray(roster).replace("12", "7"), "reject duplicate member IDs");
    rejectMembers(QByteArray(70000, ' ') + roster, "bound the member response size");
    handler = [&](QTcpSocket *s, const QByteArray &) { respond(s, 401, "{}"); };
    gateway.listRooms();
    check(waitFor([&] { return expired == 1; }) && !gateway.authenticated(),
          "current room directory handles an expired session");

    QByteArray json;
    for (const auto &entry : diagnostics) json += QJsonDocument::fromVariant(entry).toJson();
    check(!json.contains("test-password-secret") && !json.contains("test-session-secret")
          && !json.contains("test-phone") && !json.contains("Authorization"),
          "request diagnostics exclude credentials and request bodies");
    bool timeoutStage = false;
    for (const auto &entry : diagnostics)
        if (entry.value("timed_out").toBool() && entry.contains("request_sent_ms")
                && entry.value("elapsed_ms").toInt() >= 3500) timeoutStage = true;
    check(timeoutStage, "diagnostics retain elapsed time and final network phase");
    return 0;
}
