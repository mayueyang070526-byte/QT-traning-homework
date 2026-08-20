#ifndef USERDAO_H
#define USERDAO_H

#include <QSqlDatabase>
#include <QString>
#include <QByteArray>

#include <vector>
#include <optional>
#include <utility>
#include <stdexcept>

/**
 * @brief 用户数据访问异常
 *
 * UserDao 所有操作中产生的错误均通过本异常抛出，错误信息为 UTF-8 编码的中文，
 * 可通过 what() 获取，亦可通过将 message 传入 QString::fromUtf8 还原。
 */
class UserDaoException : public std::runtime_error
{
public:
    explicit UserDaoException(const QString &message);
};

/**
 * @brief 用户信息（查询结果返回）
 */
struct UserInfo
{
    int id;                 ///< 用户唯一 ID（自增主键）
    QString username;      ///< 用户名
    QString passwordHash;  ///< 密码哈希值（SHA-256 十六进制）
};

/**
 * @brief 单条登录日志（查询结果返回）
 */
struct LoginLogEntry
{
    int id;                 ///< 日志自增 ID
    QString username;       ///< 尝试登录的用户名
    QString method;         ///< 登录方式："password" | "face"
    bool success;           ///< 是否认证成功
    float similarity;       ///< 相似度（密码登录为 1.0）
    QString timestamp;      ///< 时间戳 "yyyy-MM-dd HH:mm:ss"
};

/**
 * @brief 登录统计汇总（供可视化仪表盘使用）
 */
struct LoginStats
{
    int total = 0;          ///< 登录总次数
    int successCount = 0;   ///< 成功次数
    int failedCount = 0;    ///< 失败次数
    int passwordCount = 0;  ///< 密码登录次数
    int faceCount = 0;      ///< 人脸登录次数

    /// 成功率（0.0 ~ 1.0，无记录时为 0）
    double successRate() const
    {
        return total > 0 ? static_cast<double>(successCount) / total : 0.0;
    }
};

/**
 * @brief 用户数据访问对象（DAO）
 *
 * 基于 Qt 6.x 与 SQLite，提供：
 *  1. 用户注册：明文密码经 SHA-256 哈希后入库；
 *  2. 人脸特征存储：512 维 float 向量序列化并加密后入库；
 *  3. 人脸特征读取：从数据库读出并解密还原为 512 维向量。
 *
 * 本类不包含任何 UI 相关代码，可在控制台或 GUI 程序中复用。
 *
 * 使用示例：
 * @code
 *   UserDao dao("my_conn", "users.db");
 *   dao.initDatabase();
 *   int id = dao.registerUser("alice", "P@ssw0rd");
 *
 *   std::vector<float> feat(512, 0.123f);
 *   dao.saveFaceFeature(id, feat);
 *
 *   auto read = dao.loadFaceFeature(id);   // 还原为 512 维
 * @endcode
 */
class UserDao
{
public:
    /// 人脸特征向量维度
    static constexpr int kFaceFeatureDim = 512;

    /**
     * @brief 构造函数，打开（不存在则创建）SQLite 数据库文件
     * @param connectionName 数据库连接名（同一连接名不可重复创建）
     * @param dbPath SQLite 数据库文件路径
     * @throw UserDaoException 打开数据库失败时抛出
     */
    UserDao(const QString &connectionName = QStringLiteral("face_user_connection"),
            const QString &dbPath = QStringLiteral("users.db"));

    /// 析构函数，关闭连接并移除数据库连接
    ~UserDao();

    UserDao(const UserDao &) = delete;
    UserDao &operator=(const UserDao &) = delete;

    /**
     * @brief 初始化数据库，创建 users 表（若不存在）
     * @return 创建成功返回 true
     * @throw UserDaoException 建表失败时抛出
     */
    bool initDatabase();

    /**
     * @brief 用户注册
     * @param username 用户名（不可为空且必须唯一）
     * @param password 明文密码（内部使用 SHA-256 哈希后存储）
     * @return 新注册用户的自增 ID
     * @throw UserDaoException 用户名为空、密码为空、用户名重复或数据库错误时抛出
     */
    int registerUser(const QString &username, const QString &password);

    /**
     * @brief 存储人脸特征向量
     *
     * 将 512 维特征向量序列化并加密后，写入 users.face_feature 字段。
     * @param userId 用户 ID
     * @param feature 512 维特征向量
     * @throw UserDaoException 维度不符、用户不存在或数据库错误时抛出
     */
    void saveFaceFeature(int userId, const std::vector<float> &feature);

    /**
     * @brief 读取人脸特征向量
     *
     * 从数据库读出加密特征，解密并反序列化为 512 维向量。
     * @param userId 用户 ID
     * @return 512 维特征向量
     * @throw UserDaoException 用户不存在、无特征数据或解密反序列化失败时抛出
     */
    std::vector<float> loadFaceFeature(int userId);

    /**
     * @brief 根据用户名查询用户信息
     * @param username 用户名
     * @return 用户信息（未找到返回 std::nullopt）
     * @throw UserDaoException 数据库错误时抛出
     */
    std::optional<UserInfo> findUserByName(const QString &username);

    /**
     * @brief 根据用户 ID 查询用户信息
     * @param userId 用户 ID
     * @return 用户信息（未找到返回 std::nullopt）
     * @throw UserDaoException 数据库错误时抛出
     */
    std::optional<UserInfo> findUserById(int userId);

    /**
     * @brief 对明文密码进行 SHA-256 哈希
     * @param password 明文密码
     * @return 64 位十六进制哈希字符串
     */
    static QString hashPassword(const QString &password);

    // ============================================================
    // 登录日志（供可视化仪表盘使用）
    // ============================================================

    /**
     * @brief 追加一条登录日志
     * @param username 尝试登录的用户名
     * @param method 登录方式："password" | "face"
     * @param success 是否成功
     * @param similarity 相似度（密码登录成功传 1.0，失败传 0.0）
     * @throw UserDaoException 写入失败时抛出
     */
    void addLoginLog(const QString &username, const QString &method,
                     bool success, float similarity);

    /**
     * @brief 获取最近 limit 条登录日志（按时间倒序）
     * @param limit 最多返回条数
     */
    std::vector<LoginLogEntry> getRecentLogs(int limit = 50);

    /**
     * @brief 获取登录统计汇总
     */
    LoginStats getLoginStats();

    /**
     * @brief 获取近 days 天每日登录次数
     * @param days 统计天数（含今天）
     * @return 键值对列表：{日期 "yyyy-MM-dd", 登录次数}，按日期升序
     */
    std::vector<std::pair<QString, int>> getLoginTrend(int days = 7);

private:
    QSqlDatabase m_db;          ///< 数据库连接
    QString m_connectionName;   ///< 连接名称
    QString m_dbPath;            ///< 数据库文件路径

    /// 获取对称加密密钥（由 SHA-256 派生的 32 字节密钥）
    static QByteArray encryptionKey();

    /// 将特征向量序列化为 QByteArray（按机器本地字节序连续存放）
    static QByteArray serializeFeature(const std::vector<float> &feature);

    /// 将 QByteArray 反序列化为特征向量
    static std::vector<float> deserializeFeature(const QByteArray &data);

    /// 加密数据（XOR 流密码，密钥循环使用）
    static QByteArray encrypt(const QByteArray &data, const QByteArray &key);

    /// 解密数据（与加密为同一运算）
    static QByteArray decrypt(const QByteArray &data, const QByteArray &key);
};

#endif // USERDAO_H
