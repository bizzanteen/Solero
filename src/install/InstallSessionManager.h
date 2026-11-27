#pragma once
#include <QObject>
#include <QJsonObject>
#include <QHash>
#include <functional>
#include <memory>

namespace solero {
class Profile;
class InstallSessionManager : public QObject {
    Q_OBJECT
public:
    explicit InstallSessionManager(QObject* parent=nullptr);
    ~InstallSessionManager() override;
    void setProfile(Profile* profile) { m_profile=profile; }
    void setBusyCheck(std::function<bool()> check) { m_busyCheck=std::move(check); }
    bool isInstalling() const { return !m_committing.isEmpty(); }
    QJsonObject handle(const QString& action,const QJsonObject& req);
signals:
    void installed(const QString& modId);
private:
    struct Session;
    Profile* m_profile=nullptr;
    QHash<QString,std::shared_ptr<Session>> m_sessions;
    std::function<bool()> m_busyCheck;
    QString m_committing;
    QJsonObject prepare(const QJsonObject& req);
    QJsonObject describe(const std::shared_ptr<Session>& session);
    QJsonObject commit(const std::shared_ptr<Session>& session);
};
}
