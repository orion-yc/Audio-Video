#pragma once

#include "release_update.h"

#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QSaveFile>
#include <QSettings>

class QCheckBox;
class QLabel;
class QToolButton;

class ReleaseUpdater final : public QObject {
    Q_OBJECT
public:
    ReleaseUpdater(QToolButton *button, QLabel *version, QLabel *status, QCheckBox *automatic);
    ~ReleaseUpdater() override;
    void checkOnShow();
    void setPaused(bool paused);
signals:
    void installStarted();
private:
    void check(bool automatic);
    void download();
    void cancel();
    void resetButton();
    void openDownload();

    QToolButton *m_button;
    QLabel *m_status;
    QCheckBox *m_automatic;
    QSettings m_settings;
    QNetworkAccessManager m_network;
    QNetworkReply *m_reply = nullptr;
    ReleaseUpdate m_update;
    QSaveFile m_file;
    QString m_readyPath;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    bool m_portable = true;
    bool m_paused = false;
};
