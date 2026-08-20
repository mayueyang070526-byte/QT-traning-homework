#include "userdao.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QCryptographicHash>
#include <QVariant>
#include <QIODevice>
#include <QDateTime>

#include <cstring>  // std::memcpy

// ============================================================
// UserDaoException 实现
// ============================================================

UserDaoException::UserDaoException(const QString &message)
    // 统一转为 UTF-8，保证 what() 在任意系统环境下均输出正确的中文
    : std::runtime_error(message.toUtf8().toStdString())
{
}

// ============================================================
// UserDao 实现
// ============================================================

UserDao::UserDao(const QString &connectionName, const QString &dbPath)
    : m_connectionName(connectionName)
    , m_dbPath(dbPath)
{
    // 若已存在同名连接则先移除，避免 QSqlDatabase::addDatabase 报重复连接
    if (QSqlDatabase::contains(m_connectionName)) {
        QSqlDatabase::removeDatabase(m_connectionName);
    }

    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(m_dbPath);

    // 打开数据库（文件不存在时 SQLite 会自动创建）
    if (!m_db.open()) {
        throw UserDaoException(QStringLiteral("无法打开数据库: %1")
                                   .arg(m_db.lastError().text()));
    }
}

UserDao::~UserDao()
{
    if (m_db.isOpen()) {
        m_db.close();
    }
    // 移除连接前必须让 m_db 失效，否则 Qt 会输出“连接仍在使用”警告
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connectionName);
}

bool UserDao::initDatabase()
{
    // 建表 SQL：face_feature 字段存储加密后的特征向量（BLOB）
    const QString sql = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS users ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, "
        "  username TEXT NOT NULL UNIQUE, "
        "  password_hash TEXT NOT NULL, "
        "  face_feature BLOB)");

    QSqlQuery query(m_db);
    if (!query.exec(sql)) {
        throw UserDaoException(QStringLiteral("创建表失败: %1")
                                   .arg(query.lastError().text()));
    }

    // 登录日志表：记录每一次认证尝试，供可视化仪表盘统计
    const QString logSql = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS login_logs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT, "
        "  username TEXT NOT NULL, "
        "  method TEXT NOT NULL, "
        "  success INTEGER NOT NULL DEFAULT 0, "
        "  similarity REAL NOT NULL DEFAULT 0, "
        "  timestamp TEXT NOT NULL)");

    if (!query.exec(logSql)) {
        throw UserDaoException(QStringLiteral("创建登录日志表失败: %1")
                                   .arg(query.lastError().text()));
    }

    return true;
}

int UserDao::registerUser(const QString &username, const QString &password)
{
    // ---------- 参数校验 ----------
    if (username.trimmed().isEmpty()) {
        throw UserDaoException(QStringLiteral("用户名不能为空"));
    }
    if (password.isEmpty()) {
        throw UserDaoException(QStringLiteral("密码不能为空"));
    }

    // ---------- 密码哈希（SHA-256）----------
    const QString hash = hashPassword(password);

    // ---------- 写入数据库 ----------
    // 使用预编译语句绑定参数，防止 SQL 注入
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO users (username, password_hash) VALUES (?, ?)"));
    query.addBindValue(username.trimmed());
    query.addBindValue(hash);

    if (!query.exec()) {
        // 用户名重复时 SQLite 会违反 UNIQUE 约束，错误文本含 "UNIQUE constraint failed"
        throw UserDaoException(QStringLiteral("注册用户失败: %1")
                                   .arg(query.lastError().text()));
    }

    // 获取自增主键 ID
    const QVariant id = query.lastInsertId();
    if (!id.isValid()) {
        throw UserDaoException(QStringLiteral("无法获取新用户的 ID"));
    }
    return id.toInt();
}

void UserDao::saveFaceFeature(int userId, const std::vector<float> &feature)
{
    // ---------- 维度校验 ----------
    if (static_cast<int>(feature.size()) != kFaceFeatureDim) {
        throw UserDaoException(QStringLiteral("特征向量维度必须为 %1，实际为 %2")
                                   .arg(kFaceFeatureDim)
                                   .arg(feature.size()));
    }

    // ---------- 序列化 -> 加密 ----------
    const QByteArray serialized = serializeFeature(feature);
    const QByteArray encrypted = encrypt(serialized, encryptionKey());

    // ---------- 更新数据库 ----------
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "UPDATE users SET face_feature = ? WHERE id = ?"));
    query.addBindValue(encrypted);
    query.addBindValue(userId);

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("保存人脸特征失败: %1")
                                   .arg(query.lastError().text()));
    }

    // 影响行数为 0 表示该用户 ID 不存在
    if (query.numRowsAffected() == 0) {
        throw UserDaoException(QStringLiteral("保存人脸特征失败: 用户 ID %1 不存在")
                                   .arg(userId));
    }
}

std::vector<float> UserDao::loadFaceFeature(int userId)
{
    // ---------- 查询 ----------
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT face_feature FROM users WHERE id = ?"));
    query.addBindValue(userId);

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("查询人脸特征失败: %1")
                                   .arg(query.lastError().text()));
    }

    if (!query.next()) {
        throw UserDaoException(QStringLiteral("用户 ID %1 不存在").arg(userId));
    }

    const QByteArray encrypted = query.value(0).toByteArray();
    if (encrypted.isEmpty()) {
        throw UserDaoException(QStringLiteral("用户 ID %1 尚未录入人脸特征")
                                   .arg(userId));
    }

    // ---------- 解密 -> 反序列化 ----------
    const QByteArray decrypted = decrypt(encrypted, encryptionKey());
    return deserializeFeature(decrypted);
}

std::optional<UserInfo> UserDao::findUserByName(const QString &username)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT id, username, password_hash FROM users WHERE username = ?"));
    query.addBindValue(username.trimmed());

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("查询用户失败: %1")
                                   .arg(query.lastError().text()));
    }
    if (!query.next()) {
        return std::nullopt;
    }

    UserInfo info;
    info.id = query.value(0).toInt();
    info.username = query.value(1).toString();
    info.passwordHash = query.value(2).toString();
    return info;
}

std::optional<UserInfo> UserDao::findUserById(int userId)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT id, username, password_hash FROM users WHERE id = ?"));
    query.addBindValue(userId);

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("查询用户失败: %1")
                                   .arg(query.lastError().text()));
    }
    if (!query.next()) {
        return std::nullopt;
    }

    UserInfo info;
    info.id = query.value(0).toInt();
    info.username = query.value(1).toString();
    info.passwordHash = query.value(2).toString();
    return info;
}

QString UserDao::hashPassword(const QString &password)
{
    // SHA-256 哈希后转为 64 位十六进制字符串存储
    const QByteArray hash = QCryptographicHash::hash(
        password.toUtf8(), QCryptographicHash::Sha256);
    return QString::fromLatin1(hash.toHex());
}

// ============================================================
// 登录日志
// ============================================================

void UserDao::addLoginLog(const QString &username, const QString &method,
                          bool success, float similarity)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO login_logs (username, method, success, similarity, timestamp) "
        "VALUES (?, ?, ?, ?, ?)"));
    query.addBindValue(username);
    query.addBindValue(method);
    query.addBindValue(success ? 1 : 0);
    query.addBindValue(similarity);
    query.addBindValue(
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("写入登录日志失败: %1")
                                   .arg(query.lastError().text()));
    }
}

std::vector<LoginLogEntry> UserDao::getRecentLogs(int limit)
{
    std::vector<LoginLogEntry> logs;

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT id, username, method, success, similarity, timestamp "
        "FROM login_logs ORDER BY id DESC LIMIT ?"));
    query.addBindValue(limit);

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("查询登录日志失败: %1")
                                   .arg(query.lastError().text()));
    }

    while (query.next()) {
        LoginLogEntry e;
        e.id = query.value(0).toInt();
        e.username = query.value(1).toString();
        e.method = query.value(2).toString();
        e.success = query.value(3).toInt() != 0;
        e.similarity = query.value(4).toFloat();
        e.timestamp = query.value(5).toString();
        logs.push_back(std::move(e));
    }
    return logs;
}

LoginStats UserDao::getLoginStats()
{
    LoginStats s;

    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
            "SELECT COUNT(*), "
            "       SUM(success), "
            "       SUM(CASE WHEN method = 'password' THEN 1 ELSE 0 END), "
            "       SUM(CASE WHEN method = 'face' THEN 1 ELSE 0 END) "
            "FROM login_logs"))) {
        throw UserDaoException(QStringLiteral("统计登录数据失败: %1")
                                   .arg(query.lastError().text()));
    }

    if (query.next()) {
        s.total = query.value(0).toInt();
        s.successCount = query.value(1).toInt();
        s.passwordCount = query.value(2).toInt();
        s.faceCount = query.value(3).toInt();
    }
    s.failedCount = s.total - s.successCount;
    return s;
}

std::vector<std::pair<QString, int>> UserDao::getLoginTrend(int days)
{
    std::vector<std::pair<QString, int>> trend;

    // 起始日期（含今天往前推 days-1 天），时间戳字符串可直接按字典序比较
    const QString from = QDateTime::currentDateTime()
                             .addDays(-(days - 1))
                             .toString(QStringLiteral("yyyy-MM-dd 00:00:00"));

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT substr(timestamp, 1, 10) AS d, COUNT(*) "
        "FROM login_logs WHERE timestamp >= ? "
        "GROUP BY d ORDER BY d"));
    query.addBindValue(from);

    if (!query.exec()) {
        throw UserDaoException(QStringLiteral("统计登录趋势失败: %1")
                                   .arg(query.lastError().text()));
    }

    while (query.next()) {
        trend.push_back({query.value(0).toString(), query.value(1).toInt()});
    }
    return trend;
}

// ============================================================
// 私有辅助方法实现
// ============================================================

QByteArray UserDao::encryptionKey()
{
    // 注意：此处密钥仅为演示用途。
    // 生产环境应通过安全的密钥管理服务（KMS）或外部配置获取，切勿硬编码于源码。
    // 使用 SHA-256 派生固定 32 字节密钥，保证长度足够覆盖数据。
    static const QByteArray key = QCryptographicHash::hash(
        QStringLiteral("FACE_FEATURE_SECRET_KEY_v1_2026").toUtf8(),
        QCryptographicHash::Sha256);
    return key;
}

QByteArray UserDao::serializeFeature(const std::vector<float> &feature)
{
    // 直接按机器本地字节序连续存放每个 float（x86/ARM 均为小端）。
    // 说明：若需跨架构迁移数据库文件，应统一转为网络字节序（大端）。
    if (feature.empty()) {
        return {};
    }
    const char *raw = reinterpret_cast<const char *>(feature.data());
    const int byteCount = static_cast<int>(feature.size() * sizeof(float));
    return QByteArray(raw, byteCount);
}

std::vector<float> UserDao::deserializeFeature(const QByteArray &data)
{
    if (data.isEmpty()) {
        return {};
    }

    // 字节数必须为 sizeof(float) 的整数倍，否则数据损坏
    if (data.size() % static_cast<int>(sizeof(float)) != 0) {
        throw UserDaoException(QStringLiteral("特征数据长度异常，无法反序列化"));
    }

    const int count = data.size() / static_cast<int>(sizeof(float));
    std::vector<float> feature(static_cast<size_t>(count));
    std::memcpy(feature.data(), data.constData(), static_cast<size_t>(data.size()));
    return feature;
}

QByteArray UserDao::encrypt(const QByteArray &data, const QByteArray &key)
{
    // 简单 XOR 流密码：32 字节密钥循环异或。
    // 说明：XOR 仅为演示用途，生产环境请改用 AES-256-GCM 等标准对称加密
    //       （可借助 Qt 的 QCA 库或 OpenSSL 实现）。
    if (key.isEmpty()) {
        return data;  // 无密钥则原样返回（不应出现于正常流程）
    }

    QByteArray result;
    result.resize(data.size());
    const int keyLen = key.size();
    for (int i = 0; i < data.size(); ++i) {
        result[i] = static_cast<char>(data[i] ^ key[i % keyLen]);
    }
    return result;
}

QByteArray UserDao::decrypt(const QByteArray &data, const QByteArray &key)
{
    // XOR 对称加密：加密与解密为同一运算
    return encrypt(data, key);
}
