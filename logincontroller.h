#ifndef LOGINCONTROLLER_H
#define LOGINCONTROLLER_H

#include <QObject>
#include <QString>

#include <utility>

#include "cameramanager.h"
#include "faceauthworker.h"
#include "userdao.h"

/**
 * @brief 登录流程业务中枢
 *
 * 组合 CameraManager（摄像头采集）、FaceAuthWorker（AI 人脸推理）
 * 和 UserDao（数据库访问），通过 Qt 信号槽串联多种登录方式。
 *
 * 支持的登录方式：
 *   1. 账号密码登录：startPasswordLogin() → 数据库查询 + SHA-256 哈希比对
 *   2. 人脸识别登录：startFaceLogin() → 摄像头采集 + AI 推理 + 余弦相似度比对
 *
 * 人脸登录流程：
 *   1. startFaceLogin(userId) → 从数据库加载用户人脸特征
 *   2. 启动 FaceAuthWorker 子线程（加载 ONNX 模型）
 *   3. 启动 CameraManager 采集实时视频帧
 *   4. CameraManager::frameReady → FaceAuthWorker::processFrame（信号槽直连）
 *   5. FaceAuthWorker::authResult → LoginController::onAuthResult
 *   6. 若相似度 > 阈值 → 登录成功，停止摄像头和 AI 线程
 *   7. 否则继续采集处理，直到成功、手动停止或出错
 *
 * 状态机：
 *   Idle → Capturing → Processing → Success / Failed → Idle
 *
 * 安全保证：
 *   - 登录成功、失败或手动停止后，均执行 cleanup() 释放硬件资源
 *   - 析构时自动停止摄像头并等待 AI 线程安全退出
 */
class LoginController : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief 登录流程状态
     */
    enum class State {
        Idle,       ///< 未启动，等待开始
        Capturing,  ///< 摄像头已启动，模型加载中（准备阶段）
        Processing, ///< 模型已就绪，正在处理视频帧（活跃阶段）
        Success,    ///< 登录成功（终态）
        Failed      ///< 登录失败（终态）
    };
    Q_ENUM(State)

    explicit LoginController(QObject *parent = nullptr);
    ~LoginController() override;

    LoginController(const LoginController &) = delete;
    LoginController &operator=(const LoginController &) = delete;

    // ---- 配置接口（须在 startFaceLogin 之前调用） ----

    /// 设置 FaceNet ONNX 模型路径
    void setModelPath(const QString &path);

    /// 设置 Haar 级联分类器 XML 路径
    void setHaarCascadePath(const QString &path);

    /// 设置 SQLite 数据库文件路径
    void setDatabasePath(const QString &path);

    /// 设置认证通过阈值（余弦相似度，默认 0.6）
    void setThreshold(float threshold);

    /// 获取当前状态
    State state() const;

    /**
     * @brief 确保默认用户存在（若不存在则自动注册）
     *
     * 用于系统初始化时创建管理员账号。
     * @param username 用户名
     * @param password 明文密码
     */
    void ensureDefaultUser(const QString &username, const QString &password);

    // ---- 登录日志查询（供可视化仪表盘使用） ----

    /// 获取最近 limit 条登录日志（内部对数据库错误做了兜底，返回空）
    std::vector<LoginLogEntry> recentLogs(int limit = 50) const;

    /// 获取登录统计汇总（数据库异常时返回全零）
    LoginStats loginStats() const;

    /// 获取近 days 天每日登录次数（数据库异常时返回空）
    std::vector<std::pair<QString, int>> loginTrend(int days = 7) const;

public slots:
    /**
     * @brief 启动人脸登录流程（按用户 ID）
     *
     * 从数据库加载该用户的人脸特征，配置 AI 线程，
     * 启动摄像头和 AI 线程，开始实时认证。
     *
     * @param userId 已注册用户的 ID
     * @return 成功启动返回 true（状态非 Idle 时拒绝）
     */
    bool startFaceLogin(int userId);

    /**
     * @brief 启动人脸登录流程（按用户名）
     * @param username 已注册用户的用户名
     * @return 成功启动返回 true
     */
    bool startFaceLogin(const QString &username);

    /**
     * @brief 启动账号密码登录流程
     *
     * 从数据库查询用户名，将输入密码进行 SHA-256 哈希后与数据库存储的哈希比对。
     * 验证通过后直接进入 Success 状态，无需摄像头和 AI 线程。
     *
     * @param username 用户名
     * @param password 明文密码
     * @return 验证通过返回 true
     */
    bool startPasswordLogin(const QString &username, const QString &password);

    /**
     * @brief 停止登录流程并释放硬件资源
     *
     * 关闭摄像头、停止 AI 线程，状态回到 Idle。
     */
    void stop();

    /**
     * @brief 重置为 Idle 状态（在 Success 或 Failed 后调用）
     *
     * 允许重新发起 startFaceLogin。
     */
    void reset();

    /**
     * @brief 启动人脸录入流程（按用户名）
     *
     * 启动摄像头和 AI 线程（注册模式），检测到人脸后提取特征并保存到数据库。
     * 录入成功后自动停止，发射 faceRegistrationSuccess 信号。
     *
     * @param username 已注册用户的用户名
     * @return 成功启动返回 true
     */
    bool startFaceRegistration(const QString &username);

    /**
     * @brief 注册新用户并录入人脸（完整注册流程）
     *
     * 流程：
     *   1. 检查用户名是否已存在
     *   2. 在数据库中创建新用户（用户名 + 密码）
     *   3. 发射 userAccountCreated 信号通知 UI
     *   4. 自动启动人脸录入流程
     *
     * 人脸录入成功后，发射 faceRegistrationSuccess 信号。
     * 之后用户即可使用人脸识别或账号密码登录。
     *
     * @param username 用户名（必须唯一）
     * @param password 明文密码
     * @return 成功启动返回 true
     */
    bool registerNewUser(const QString &username, const QString &password);

signals:
    /// 状态变化通知
    void stateChanged(LoginController::State state);

    /// 登录成功（携带用户 ID 和相似度）
    void loginSuccess(int userId, float similarity);

    /// 登录失败（携带原因）
    void loginFailed(const QString &reason);

    /// 实时相似度更新（每帧推理完成后发射）
    void similarityUpdated(float similarity);

    /// 错误信息（非致命错误，流程可能继续）
    void errorOccurred(const QString &error);

    /// 摄像头帧到达（转发自 CameraManager，供 UI 显示用）
    /// 注意：此信号与 frameReady→processFrame 并行，
    ///       processFrame 仅入队（非阻塞），此信号触发 UI 绘制。
    void videoFrameReady(const cv::Mat &frame);

    /// 人脸录入成功
    void faceRegistrationSuccess();

    /// 人脸录入失败
    void faceRegistrationFailed(const QString &reason);

    /// 新用户账号创建成功（即将开始人脸录入）
    void userAccountCreated(int userId, const QString &username);

private slots:
    /// AI 认证结果回调
    void onAuthResult(bool success, float similarity);

    /// AI 模型加载完成回调
    void onModelLoaded();

    /// 错误回调（摄像头或 AI 线程）
    void onError(const QString &error);

    /// 人脸特征提取完成回调（注册模式）
    void onFeatureExtracted(const std::vector<float> &feature);

private:
    /// 设置状态并发射 stateChanged 信号
    void setState(State newState);

    /// 释放硬件资源：停止摄像头 + 停止 AI 线程
    void cleanup();

    /// 从数据库加载用户人脸特征并配置 AI 线程
    bool loadUserFeature(int userId);

    /// 记录一条登录日志（数据库异常时静默忽略，不影响主流程）
    void recordLogin(const QString &username, const QString &method,
                     bool success, float similarity);

    // ---- 模块实例（LoginController 拥有所有权） ----
    CameraManager *m_camera;     ///< 摄像头管理器
    FaceAuthWorker *m_worker;    ///< AI 人脸推理线程
    UserDao *m_dao;             ///< 数据库访问对象

    // ---- 状态与配置 ----
    State m_state;              ///< 当前流程状态
    int m_currentUserId;        ///< 当前登录用户 ID
    QString m_currentUsername;  ///< 当前登录用户名（用于日志记录）
    float m_threshold;          ///< 认证阈值

    // ---- 活体校验（连续帧稳定匹配） ----
    float m_bestSimilarity = 0.0f;  ///< 本次人脸登录过程中最高相似度
    int m_consecutiveHits = 0;      ///< 连续相似度达标的帧数
    static constexpr int kRequiredConsecutiveHits = 3;  ///< 需连续达标帧数

    QString m_modelPath;        ///< ONNX 模型路径
    QString m_haarCascadePath;   ///< Haar 分类器路径
    QString m_dbPath;           ///< 数据库文件路径

    bool m_registrationMode = false;  ///< 是否处于人脸录入模式
    bool m_modelLoaded = false;       ///< AI 线程模型是否已加载（常驻模式）
};

#endif // LOGINCONTROLLER_H
