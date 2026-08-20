#include "logincontroller.h"

#include <QDebug>

// ============================================================
// 构造 / 析构
// ============================================================

LoginController::LoginController(QObject *parent)
    : QObject(parent)
    , m_camera(nullptr)
    , m_worker(nullptr)
    , m_dao(nullptr)
    , m_state(State::Idle)
    , m_currentUserId(-1)
    , m_threshold(0.6f)
{
    // 注册元类型，使 featureExtracted 信号在队列连接中可正确传递
    qRegisterMetaType<std::vector<float>>("std::vector<float>");

    // 创建子模块（以 this 为父对象，析构时自动释放）
    m_camera = new CameraManager(this);
    m_worker = new FaceAuthWorker(this);

    // 默认从 Qt 资源系统加载模型和分类器
    m_modelPath = QStringLiteral(":/models/facenet.onnx");
    m_haarCascadePath = QStringLiteral(":/models/haarcascade_frontalface_alt2.xml");

    // 创建数据库访问对象
    m_dbPath = QStringLiteral("users.db");
    try {
        m_dao = new UserDao(QStringLiteral("login_controller_conn"), m_dbPath);
        m_dao->initDatabase();
    } catch (const std::exception &e) {
        qWarning() << "数据库初始化失败:" << e.what();
        // m_dao 可能为 nullptr，后续 loadUserFeature 会处理
    }

    // ---- 信号槽连接 ----

    // 摄像头帧 → AI 线程处理（直连，高效）
    // CameraManager 和 FaceAuthWorker 均在主线程，
    // frameReady 触发 processFrame，后者仅加锁入队并唤醒子线程，非阻塞。
    connect(m_camera, &CameraManager::frameReady,
            m_worker, &FaceAuthWorker::processFrame);

    // 摄像头帧 → 转发给 UI 显示（信号到信号连接，直连，主线程内）
    // 同一 frameReady 信号驱动两个直连目标：
    //   1. processFrame（入队给子线程推理）
    //   2. videoFrameReady（转发给 MainWindow 绘制画面）
    connect(m_camera, &CameraManager::frameReady,
            this, &LoginController::videoFrameReady);

    // AI 认证结果 → 控制器处理
    // 【关键】必须使用 Qt::QueuedConnection！
    // FaceAuthWorker 的对象在线程亲和性上属于主线程（以 this 为父对象），
    // 但 authResult 信号是在 run() 中从子线程发射的。
    // 若使用默认 AutoConnection，由于发送方和接收方同属主线程，
    // 会解析为 DirectConnection，导致 onAuthResult 在子线程执行——
    // 这会引发两个致命问题：
    //   1. onAuthResult → similarityUpdated → MainWindow 更新 UI 控件（子线程操作 UI → 崩溃）
    //   2. onAuthResult → cleanup() → m_worker->wait()（子线程等待自身结束 → 死锁）
    // 使用 QueuedConnection 确保槽函数在主线程事件循环中执行。
    connect(m_worker, &FaceAuthWorker::authResult,
            this, &LoginController::onAuthResult, Qt::QueuedConnection);

    // AI 模型加载完成 → 控制器更新状态（同样必须队列连接）
    connect(m_worker, &FaceAuthWorker::modelLoaded,
            this, &LoginController::onModelLoaded, Qt::QueuedConnection);

    // AI 线程错误 → 控制器处理（同样必须队列连接）
    connect(m_worker, &FaceAuthWorker::errorOccurred,
            this, &LoginController::onError, Qt::QueuedConnection);

    // 人脸特征提取完成（注册模式）→ 控制器保存到数据库（必须队列连接）
    connect(m_worker, &FaceAuthWorker::featureExtracted,
            this, &LoginController::onFeatureExtracted, Qt::QueuedConnection);

    // 摄像头错误 → 控制器处理
    connect(m_camera, &CameraManager::errorOccurred,
            this, &LoginController::onError);
}

LoginController::~LoginController()
{
    cleanup();
    // 析构时停止常驻 AI 线程
    if (m_worker) {
        m_worker->stop();
        m_worker->wait(5000);
    }
    delete m_dao;
    // m_camera 和 m_worker 以 this 为父对象，QObject 析构时自动释放
}

// ============================================================
// 配置接口
// ============================================================

void LoginController::setModelPath(const QString &path)
{
    m_modelPath = path;
}

void LoginController::setHaarCascadePath(const QString &path)
{
    m_haarCascadePath = path;
}

void LoginController::setDatabasePath(const QString &path)
{
    // 登录进行中不允许修改
    if (m_state == State::Capturing || m_state == State::Processing) {
        emit errorOccurred(QStringLiteral("登录进行中，无法修改数据库路径"));
        return;
    }

    if (m_dbPath == path)
        return;

    m_dbPath = path;

    // 重建 UserDao
    delete m_dao;
    m_dao = nullptr;

    try {
        m_dao = new UserDao(QStringLiteral("login_controller_conn"), m_dbPath);
        m_dao->initDatabase();
    } catch (const std::exception &e) {
        qWarning() << "数据库初始化失败:" << e.what();
    }
}

void LoginController::setThreshold(float threshold)
{
    m_threshold = threshold;
}

LoginController::State LoginController::state() const
{
    return m_state;
}

void LoginController::ensureDefaultUser(const QString &username, const QString &password)
{
    if (!m_dao)
        return;

    try {
        auto user = m_dao->findUserByName(username);
        if (!user) {
            int id = m_dao->registerUser(username, password);
            qDebug() << "默认用户已创建:" << username << "ID:" << id;
        }
    } catch (const UserDaoException &e) {
        qWarning() << "创建默认用户失败:" << e.what();
    }
}

// ============================================================
// 登录日志查询
// ============================================================

std::vector<LoginLogEntry> LoginController::recentLogs(int limit) const
{
    if (!m_dao)
        return {};
    try {
        return m_dao->getRecentLogs(limit);
    } catch (const UserDaoException &e) {
        qWarning() << "查询登录日志失败:" << e.what();
        return {};
    }
}

LoginStats LoginController::loginStats() const
{
    if (!m_dao)
        return {};
    try {
        return m_dao->getLoginStats();
    } catch (const UserDaoException &e) {
        qWarning() << "统计登录数据失败:" << e.what();
        return {};
    }
}

std::vector<std::pair<QString, int>> LoginController::loginTrend(int days) const
{
    if (!m_dao)
        return {};
    try {
        return m_dao->getLoginTrend(days);
    } catch (const UserDaoException &e) {
        qWarning() << "统计登录趋势失败:" << e.what();
        return {};
    }
}

void LoginController::recordLogin(const QString &username, const QString &method,
                                  bool success, float similarity)
{
    if (!m_dao)
        return;
    try {
        m_dao->addLoginLog(username, method, success, similarity);
    } catch (const UserDaoException &e) {
        qWarning() << "记录登录日志失败:" << e.what();
    }
}

// ============================================================
// 登录流程
// ============================================================

bool LoginController::startFaceLogin(const QString &username)
{
    if (m_state != State::Idle) {
        emit errorOccurred(QStringLiteral("当前状态非 Idle，无法启动登录"));
        return false;
    }

    if (!m_dao) {
        emit loginFailed(QStringLiteral("数据库未初始化"));
        return false;
    }

    m_currentUsername = username;

    try {
        auto user = m_dao->findUserByName(username);
        if (!user) {
            recordLogin(username, QStringLiteral("face"), false, 0.0f);
            emit loginFailed(QStringLiteral("用户不存在: %1").arg(username));
            return false;
        }
        return startFaceLogin(user->id);
    } catch (const UserDaoException &e) {
        emit loginFailed(QString::fromUtf8(e.what()));
        return false;
    }
}

bool LoginController::startFaceLogin(int userId)
{
    if (m_state != State::Idle) {
        emit errorOccurred(QStringLiteral("当前状态非 Idle，无法启动登录"));
        return false;
    }

    // 重置活体校验状态
    m_bestSimilarity = 0.0f;
    m_consecutiveHits = 0;

    // 1. 从数据库加载用户人脸特征
    if (!loadUserFeature(userId)) {
        recordLogin(m_currentUsername, QStringLiteral("face"), false, 0.0f);
        return false;
    }

    m_currentUserId = userId;

    // 2. 配置 AI 线程
    m_worker->setModelPath(m_modelPath);
    m_worker->setHaarCascadePath(m_haarCascadePath);
    m_worker->setThreshold(m_threshold);

    // 3. 启动 AI 线程（仅首次启动，后续复用常驻线程避免重新加载模型）
    if (!m_worker->isRunning()) {
        m_modelLoaded = false;
        m_worker->start();
    }

    // 4. 启动摄像头（立即开始采集，帧将进入 AI 线程队列）
    if (!m_camera->start()) {
        // 摄像头启动失败，不停止常驻 AI 线程
        recordLogin(m_currentUsername, QStringLiteral("face"), false, 0.0f);
        setState(State::Failed);
        emit loginFailed(QStringLiteral("摄像头启动失败"));
        return false;
    }

    // 5. 进入状态：模型已加载则直接 Processing，否则 Capturing 等待加载
    if (m_modelLoaded)
        setState(State::Processing);
    else
        setState(State::Capturing);

    return true;
}

bool LoginController::startPasswordLogin(const QString &username, const QString &password)
{
    if (m_state != State::Idle) {
        emit errorOccurred(QStringLiteral("当前状态非 Idle，无法启动登录"));
        return false;
    }

    if (!m_dao) {
        emit loginFailed(QStringLiteral("数据库未初始化"));
        return false;
    }

    m_currentUsername = username;

    try {
        // 1. 查询用户
        auto user = m_dao->findUserByName(username);
        if (!user) {
            recordLogin(username, QStringLiteral("password"), false, 0.0f);
            emit loginFailed(QStringLiteral("用户不存在: %1").arg(username));
            return false;
        }

        // 2. 验证密码：SHA-256 哈希比对
        QString inputHash = UserDao::hashPassword(password);
        if (inputHash != user->passwordHash) {
            recordLogin(username, QStringLiteral("password"), false, 0.0f);
            emit loginFailed(QStringLiteral("密码错误"));
            return false;
        }

        // 3. 密码验证通过，直接进入成功状态
        m_currentUserId = user->id;
        recordLogin(username, QStringLiteral("password"), true, 1.0f);
        setState(State::Success);
        // similarity = 1.0 表示密码验证完全通过
        emit loginSuccess(m_currentUserId, 1.0f);
        return true;
    } catch (const UserDaoException &e) {
        emit loginFailed(QString::fromUtf8(e.what()));
        return false;
    }
}

void LoginController::stop()
{
    // 若处于人脸登录过程中且确实出现了人脸（最佳相似度 > 0）却未达标，
    // 说明是「识别不通过」的失败尝试，记录一条失败日志供仪表盘统计。
    const bool wasFaceLogin =
        (m_state == State::Capturing || m_state == State::Processing)
        && !m_registrationMode;

    // 重置注册模式标志
    m_worker->setRegistrationMode(false);
    m_registrationMode = false;
    cleanup();
    setState(State::Idle);

    if (wasFaceLogin && m_bestSimilarity > 0.0f && m_bestSimilarity < m_threshold) {
        recordLogin(m_currentUsername, QStringLiteral("face"), false, m_bestSimilarity);
    }
}

void LoginController::reset()
{
    if (m_state == State::Success || m_state == State::Failed)
        setState(State::Idle);
}

bool LoginController::startFaceRegistration(const QString &username)
{
    if (m_state != State::Idle) {
        emit faceRegistrationFailed(QStringLiteral("当前状态非 Idle，无法启动录入"));
        return false;
    }

    if (!m_dao) {
        emit faceRegistrationFailed(QStringLiteral("数据库未初始化"));
        return false;
    }

    // 查找用户
    int userId = -1;
    try {
        auto user = m_dao->findUserByName(username);
        if (!user) {
            emit faceRegistrationFailed(QStringLiteral("用户不存在: %1").arg(username));
            return false;
        }
        userId = user->id;
    } catch (const UserDaoException &e) {
        emit faceRegistrationFailed(QString::fromUtf8(e.what()));
        return false;
    }

    m_currentUserId = userId;

    // 配置 AI 线程为注册模式
    m_worker->setModelPath(m_modelPath);
    m_worker->setHaarCascadePath(m_haarCascadePath);
    m_worker->setThreshold(m_threshold);
    m_worker->setRegistrationMode(true);
    m_registrationMode = true;

    // 启动 AI 线程（仅首次启动，后续复用常驻线程）
    if (!m_worker->isRunning()) {
        m_modelLoaded = false;
        m_worker->start();
    }

    // 启动摄像头
    if (!m_camera->start()) {
        m_worker->setRegistrationMode(false);
        m_registrationMode = false;
        emit faceRegistrationFailed(QStringLiteral("摄像头启动失败"));
        return false;
    }

    // 模型已加载则直接 Processing，否则 Capturing 等待加载
    if (m_modelLoaded)
        setState(State::Processing);
    else
        setState(State::Capturing);
    return true;
}

bool LoginController::registerNewUser(const QString &username, const QString &password)
{
    if (m_state != State::Idle) {
        emit faceRegistrationFailed(QStringLiteral("当前状态非 Idle，无法注册"));
        return false;
    }

    if (!m_dao) {
        emit faceRegistrationFailed(QStringLiteral("数据库未初始化"));
        return false;
    }

    if (username.isEmpty()) {
        emit faceRegistrationFailed(QStringLiteral("用户名不能为空"));
        return false;
    }

    if (password.isEmpty()) {
        emit faceRegistrationFailed(QStringLiteral("密码不能为空"));
        return false;
    }

    // 1. 检查用户名是否已存在
    try {
        auto existing = m_dao->findUserByName(username);
        if (existing) {
            emit faceRegistrationFailed(
                QStringLiteral("用户名已存在: %1，请直接登录或更换用户名").arg(username));
            return false;
        }
    } catch (const UserDaoException &e) {
        emit faceRegistrationFailed(QString::fromUtf8(e.what()));
        return false;
    }

    // 2. 创建用户账号（用户名 + 密码哈希存入数据库）
    int userId = -1;
    try {
        userId = m_dao->registerUser(username, password);
        qDebug() << "新用户注册成功:" << username << "ID:" << userId;
    } catch (const UserDaoException &e) {
        emit faceRegistrationFailed(QString::fromUtf8(e.what()));
        return false;
    }

    // 3. 通知 UI：账号已创建，即将开始人脸录入
    emit userAccountCreated(userId, username);

    // 4. 自动启动人脸录入流程
    //    startFaceRegistration 会查找刚创建的用户并启动摄像头 + AI 线程
    return startFaceRegistration(username);
}

// ============================================================
// 内部槽函数
// ============================================================

void LoginController::onAuthResult(bool success, float similarity)
{
    // 防止终态后重复处理（QueuedConnection 下事件队列可能积压多帧结果）
    if (m_state == State::Success || m_state == State::Failed)
        return;

    // 跟踪本次登录过程中的最高相似度
    if (similarity > m_bestSimilarity)
        m_bestSimilarity = similarity;

    // 每帧都发射相似度更新（供 UI 实时显示）
    emit similarityUpdated(similarity);

    if (success) {
        // 活体校验：要求连续 kRequiredConsecutiveHits 帧相似度均达标，
        // 避免单帧误判或静态图片瞬间通过，增强认证可靠性。
        if (++m_consecutiveHits >= kRequiredConsecutiveHits) {
            recordLogin(m_currentUsername, QStringLiteral("face"), true, similarity);
            setState(State::Success);
            cleanup();
            emit loginSuccess(m_currentUserId, similarity);
        }
    } else {
        // 未达标：重置连续计数
        m_consecutiveHits = 0;
    }
}

void LoginController::onModelLoaded()
{
    // 模型加载完成，标记并从 Capturing 进入 Processing
    m_modelLoaded = true;
    if (m_state == State::Capturing)
        setState(State::Processing);
}

void LoginController::onError(const QString &error)
{
    // 防止终态后重复处理
    if (m_state == State::Success || m_state == State::Failed)
        return;

    bool wasRegistration = m_registrationMode;

    setState(State::Failed);
    cleanup();

    if (wasRegistration) {
        m_worker->setRegistrationMode(false);
        m_registrationMode = false;
        emit faceRegistrationFailed(error);
    } else {
        // 人脸登录过程中发生致命错误（模型/摄像头异常），记录失败日志
        recordLogin(m_currentUsername, QStringLiteral("face"), false, m_bestSimilarity);
        emit loginFailed(error);
    }
}

void LoginController::onFeatureExtracted(const std::vector<float> &feature)
{
    // 防止终态后重复处理
    if (m_state == State::Success || m_state == State::Failed)
        return;

    if (!m_dao || m_currentUserId < 0) {
        emit faceRegistrationFailed(QStringLiteral("数据库或用户状态异常"));
        return;
    }

    try {
        m_dao->saveFaceFeature(m_currentUserId, feature);
        // 录入成功：恢复注册模式标志，停止采集
        m_worker->setRegistrationMode(false);
        m_registrationMode = false;
        setState(State::Success);
        cleanup();
        emit faceRegistrationSuccess();
    } catch (const UserDaoException &e) {
        m_worker->setRegistrationMode(false);
        setState(State::Failed);
        cleanup();
        emit faceRegistrationFailed(QString::fromUtf8(e.what()));
    }
}

// ============================================================
// 内部方法
// ============================================================

void LoginController::setState(State newState)
{
    if (m_state == newState)
        return;

    m_state = newState;
    emit stateChanged(m_state);
}

void LoginController::cleanup()
{
    // 1. 停摄像头（停止帧采集，不再向 AI 线程投递新帧）
    if (m_camera && m_camera->isActive())
        m_camera->stop();

    // 2. AI 线程保持常驻（不调用 stop/wait），避免下次登录重新加载 90MB 模型。
    //    线程会在 condition variable 上等待新帧，几乎不消耗 CPU。
    //    线程在析构时由 ~LoginController() 统一停止。
}

bool LoginController::loadUserFeature(int userId)
{
    if (!m_dao) {
        emit loginFailed(QStringLiteral("数据库未初始化"));
        return false;
    }

    try {
        // 从数据库读取并解密用户的人脸特征向量（512 维）
        std::vector<float> feature = m_dao->loadFaceFeature(userId);
        // 将特征设置到 AI 线程（线程安全，内部有互斥锁保护）
        m_worker->setDatabaseFeature(feature);
        return true;
    } catch (const UserDaoException &e) {
        emit loginFailed(QString::fromUtf8(e.what()));
        return false;
    }
}
