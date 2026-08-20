#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "logindashboard.h"
#include "behaviorcaptcha.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QStatusBar>
#include <QPixmap>
#include <QImage>
#include <QDebug>
#include <QPainter>
#include <QBrush>
#include <QFontMetrics>
#include <QColor>
#include <QAbstractButton>

#include <opencv2/imgproc.hpp>

#include <cmath>
#include <algorithm>

// ============================================================
// 配色（深色现代风格，与仪表盘一致）
// ============================================================
namespace {
const QString COLOR_BG = "#14162b";
const QString COLOR_PANEL = "#1f2240";
const QString COLOR_BORDER = "#2e3260";
const QString COLOR_TEXT = "#eaeaf5";
const QString COLOR_MUTED = "#8a90bd";
}

// 创建统一样式的动作按钮
static QPushButton *makeActionButton(const QString &text, const QColor &color,
                                     QWidget *parent)
{
    auto *b = new QPushButton(text, parent);
    b->setMinimumHeight(42);
    b->setCursor(Qt::PointingHandCursor);
    const QColor hover = color.darker(112);
    b->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; color: white; font-size: 14px;"
        "  font-weight: bold; border: none; border-radius: 8px; }"
        "QPushButton:hover { background-color: %2; }"
        "QPushButton:disabled { background-color: #3a3d5c; color: #6c7293; }")
        .arg(color.name(), hover.name()));
    return b;
}

// 创建统一样式的输入框
static QLineEdit *makeLineEdit(const QString &placeholder, QWidget *parent)
{
    auto *e = new QLineEdit(parent);
    e->setPlaceholderText(placeholder);
    e->setMinimumHeight(40);
    e->setStyleSheet(QStringLiteral(
        "QLineEdit { background-color: %1; color: %2; padding: 4px 12px;"
        "  font-size: 14px; border: 2px solid %3; border-radius: 8px; }"
        "QLineEdit:focus { border-color: #4e73df; }"
        "QLineEdit:disabled { background-color: #1a1c33; color: #6c7293; }")
        .arg(COLOR_PANEL, COLOR_TEXT, COLOR_BORDER));
    return e;
}

// 创建统一样式的字段标签
static QLabel *makeFieldLabel(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setStyleSheet(QStringLiteral(
        "color: %1; font-size: 14px; font-weight: bold;").arg(COLOR_TEXT));
    return l;
}

// ============================================================
// 构造 / 析构
// ============================================================

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    setWindowTitle(QStringLiteral("多模态登录系统 - 人脸识别 / 账号密码"));
    resize(860, 720);

    // 隐藏空菜单栏，统一深色状态栏
    ui->menubar->setVisible(false);
    statusBar()->setStyleSheet(QStringLiteral(
        "QStatusBar { background-color: #1f2240; color: #8a90bd; }"));

    // ---- 整体深色主题 ----
    setStyleSheet(QStringLiteral(
        "QMainWindow, QWidget#centralwidget { background-color: %1; }").arg(COLOR_BG));

    // ---- 构建 UI ----
    setupUi();

    // ---- 创建登录控制器（以 this 为父对象，析构自动释放）----
    m_controller = new LoginController(this);

    // 模型和 Haar 分类器已内嵌到 Qt 资源文件中（resources.qrc），
    // LoginController 默认使用 ":/models/facenet.onnx" 和 ":/models/haarcascade_frontalface_alt2.xml"
    // 无需手动设置路径，直接使用默认值即可。
    m_controller->setDatabasePath(QStringLiteral("users.db"));
    m_controller->setThreshold(0.6f);

    // 确保默认管理员账号存在（admin / 123456）
    m_controller->ensureDefaultUser(QStringLiteral("admin"),
                                    QStringLiteral("123456"));

    // ---- 连接 LoginController 信号 → MainWindow 槽 ----
    connect(m_controller, &LoginController::stateChanged,
            this, &MainWindow::onStateChanged);
    connect(m_controller, &LoginController::loginSuccess,
            this, &MainWindow::onLoginSuccess);
    connect(m_controller, &LoginController::loginFailed,
            this, &MainWindow::onLoginFailed);
    connect(m_controller, &LoginController::similarityUpdated,
            this, &MainWindow::onSimilarityUpdated);
    connect(m_controller, &LoginController::errorOccurred,
            this, &MainWindow::onErrorOccurred);

    // 人脸录入结果
    connect(m_controller, &LoginController::faceRegistrationSuccess,
            this, &MainWindow::onFaceRegistrationSuccess);
    connect(m_controller, &LoginController::faceRegistrationFailed,
            this, &MainWindow::onFaceRegistrationFailed);

    // 新用户账号创建成功 → 通知 UI
    connect(m_controller, &LoginController::userAccountCreated,
            this, &MainWindow::onUserAccountCreated);

    // 摄像头帧 → 显示（直连，主线程内，安全更新 QLabel）
    connect(m_controller, &LoginController::videoFrameReady,
            this, &MainWindow::onVideoFrameReady);

    // 初始状态：默认密码登录模式
    setLoginMode(false);
    updateUiForState(LoginController::State::Idle);
}

MainWindow::~MainWindow()
{
    delete ui;
}

// ============================================================
// UI 构建
// ============================================================

void MainWindow::setupUi()
{
    auto *central = ui->centralwidget;
    auto *mainLayout = new QVBoxLayout(central);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(20, 16, 20, 16);

    // ---- 顶部标题栏 ----
    auto *headerLayout = new QHBoxLayout;

    auto *titleBox = new QVBoxLayout;
    auto *titleLabel = new QLabel(QStringLiteral("多模态登录系统"), central);
    titleLabel->setStyleSheet(QStringLiteral(
        "color: #eaeaf5; font-size: 22px; font-weight: bold;"));
    auto *subtitleLabel = new QLabel(
        QStringLiteral("人脸识别 · 账号密码 · 行为风控 · ONNX Runtime"), central);
    subtitleLabel->setStyleSheet(QStringLiteral(
        "color: #8a90bd; font-size: 12px;"));
    titleBox->addWidget(titleLabel);
    titleBox->addWidget(subtitleLabel);
    headerLayout->addLayout(titleBox);
    headerLayout->addStretch();

    m_dashboardButton = new QPushButton(QStringLiteral("登录日志看板"), central);
    m_dashboardButton->setCursor(Qt::PointingHandCursor);
    m_dashboardButton->setMinimumHeight(38);
    m_dashboardButton->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; color: %2; border: 1px solid %3;"
        "  border-radius: 8px; padding: 0 18px; font-size: 13px; font-weight: bold; }"
        "QPushButton:hover { background-color: #2a2d52; }")
        .arg(COLOR_PANEL, COLOR_TEXT, COLOR_BORDER));
    connect(m_dashboardButton, &QPushButton::clicked,
            this, &MainWindow::openDashboard);
    headerLayout->addWidget(m_dashboardButton);
    mainLayout->addLayout(headerLayout);

    // ---- 用户名输入行（两种登录方式共用） ----
    auto *userLayout = new QHBoxLayout;
    userLayout->addWidget(makeFieldLabel(QStringLiteral("用户名"), central));
    m_usernameEdit = makeLineEdit(QStringLiteral("请输入用户名"), central);
    m_usernameEdit->setText(QStringLiteral("admin"));  // 预填默认用户名
    userLayout->addWidget(m_usernameEdit, 1);
    mainLayout->addLayout(userLayout);

    // ---- 登录方式切换（分段式按钮） ----
    auto *modeLayout = new QHBoxLayout;
    modeLayout->setSpacing(0);

    m_modeGroup = new QButtonGroup(this);
    m_modeGroup->setExclusive(true);

    const QString modeBtnBase = QStringLiteral(
        "QPushButton { background-color: %1; color: %2;"
        "  padding: 11px; font-size: 14px; font-weight: bold; }"
        "QPushButton:checked { background-color: #4e73df; color: white; }"
        "QPushButton:disabled { color: #6c7293; }").arg(COLOR_PANEL, COLOR_MUTED);

    m_passwordModeBtn = new QPushButton(QStringLiteral("账号密码登录"), central);
    m_passwordModeBtn->setCheckable(true);
    m_passwordModeBtn->setCursor(Qt::PointingHandCursor);
    m_passwordModeBtn->setMinimumHeight(44);
    m_passwordModeBtn->setStyleSheet(modeBtnBase +
        QStringLiteral(" QPushButton { border: 2px solid %1;"
                       "  border-top-left-radius: 10px; border-bottom-left-radius: 10px; }"
                       "QPushButton:checked { border-color: #4e73df; }").arg(COLOR_BORDER));

    m_faceModeBtn = new QPushButton(QStringLiteral("人脸识别登录"), central);
    m_faceModeBtn->setCheckable(true);
    m_faceModeBtn->setCursor(Qt::PointingHandCursor);
    m_faceModeBtn->setMinimumHeight(44);
    m_faceModeBtn->setStyleSheet(modeBtnBase +
        QStringLiteral(" QPushButton { border: 2px solid %1;"
                       "  border-top-right-radius: 10px; border-bottom-right-radius: 10px; }"
                       "QPushButton:checked { border-color: #4e73df; }").arg(COLOR_BORDER));

    m_modeGroup->addButton(m_passwordModeBtn);
    m_modeGroup->addButton(m_faceModeBtn);
    m_passwordModeBtn->setChecked(true);

    connect(m_modeGroup, &QButtonGroup::buttonClicked,
            this, [this](QAbstractButton *button) {
                setLoginMode(button == m_faceModeBtn);
            });

    modeLayout->addWidget(m_passwordModeBtn, 1);
    modeLayout->addWidget(m_faceModeBtn, 1);
    mainLayout->addLayout(modeLayout);

    // ---- 堆叠面板：两种登录方式 ----
    m_modeStack = new QStackedWidget(central);
    m_modeStack->setStyleSheet(QStringLiteral(
        "QStackedWidget { background-color: transparent; }"));

    // ===================== 密码登录页 =====================
    auto *passwordPage = new QWidget(m_modeStack);
    auto *passwordLayout = new QVBoxLayout(passwordPage);
    passwordLayout->setContentsMargins(0, 8, 0, 0);
    passwordLayout->setSpacing(12);

    auto *pwdRow = new QHBoxLayout;
    pwdRow->addWidget(makeFieldLabel(QStringLiteral("密  码"), passwordPage));
    m_passwordEdit = makeLineEdit(QStringLiteral("请输入密码"), passwordPage);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    pwdRow->addWidget(m_passwordEdit, 1);
    passwordLayout->addLayout(pwdRow);

    auto *pwdBtnRow = new QHBoxLayout;
    pwdBtnRow->setSpacing(12);
    m_passwordLoginButton = makeActionButton(
        QStringLiteral("登  录"), QColor("#27ae60"), passwordPage);
    m_registerUserButton = makeActionButton(
        QStringLiteral("注册新用户"), QColor("#8e44ad"), passwordPage);
    pwdBtnRow->addWidget(m_passwordLoginButton, 1);
    pwdBtnRow->addWidget(m_registerUserButton, 1);
    passwordLayout->addLayout(pwdBtnRow);
    passwordLayout->addStretch();

    m_modeStack->addWidget(passwordPage);

    // ===================== 人脸登录页 =====================
    auto *facePage = new QWidget(m_modeStack);
    auto *faceLayout = new QVBoxLayout(facePage);
    faceLayout->setContentsMargins(0, 8, 0, 0);
    faceLayout->setSpacing(12);

    m_cameraLabel = new QLabel(facePage);
    m_cameraLabel->setMinimumHeight(300);
    m_cameraLabel->setAlignment(Qt::AlignCenter);
    m_cameraLabel->setStyleSheet(QStringLiteral(
        "QLabel { background-color: #1a1a2e; color: #6c7293;"
        "  font-size: 16px; border-radius: 10px; border: 2px solid #2d2d44; }"));
    m_cameraLabel->setText(QStringLiteral("摄像头未启动\n\n点击「开始刷脸登录」启动"));
    faceLayout->addWidget(m_cameraLabel, 1);

    auto *faceBtnRow = new QHBoxLayout;
    faceBtnRow->setSpacing(12);
    m_loginButton = makeActionButton(
        QStringLiteral("开始刷脸登录"), QColor("#4e73df"), facePage);
    m_registerFaceButton = makeActionButton(
        QStringLiteral("录入人脸"), QColor("#f39c12"), facePage);
    m_stopButton = makeActionButton(
        QStringLiteral("停止"), QColor("#e74c3c"), facePage);
    faceBtnRow->addWidget(m_loginButton, 2);
    faceBtnRow->addWidget(m_registerFaceButton, 2);
    faceBtnRow->addWidget(m_stopButton, 1);
    faceLayout->addLayout(faceBtnRow);

    m_modeStack->addWidget(facePage);
    mainLayout->addWidget(m_modeStack, 1);

    // ---- 相似度进度条行 ----
    auto *simLayout = new QHBoxLayout;
    simLayout->addWidget(makeFieldLabel(QStringLiteral("相似度"), central));
    m_similarityBar = new QProgressBar(central);
    m_similarityBar->setRange(0, 100);
    m_similarityBar->setValue(0);
    m_similarityBar->setTextVisible(false);
    m_similarityBar->setFixedHeight(18);
    m_similarityBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #2d2d44; border-radius: 9px; border: none; }"
        "QProgressBar::chunk { background-color: #4e73df; border-radius: 9px; }"));
    m_similarityValue = new QLabel("0.00", central);
    m_similarityValue->setMinimumWidth(56);
    m_similarityValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_similarityValue->setStyleSheet(QStringLiteral(
        "color: #eaeaf5; font-size: 14px; font-weight: bold;"));
    simLayout->addWidget(m_similarityBar, 1);
    simLayout->addWidget(m_similarityValue);
    mainLayout->addLayout(simLayout);

    // ---- 状态文字 ----
    m_statusLabel = new QLabel(QStringLiteral("状态：等待操作..."), central);
    m_statusLabel->setStyleSheet(QStringLiteral(
        "font-size: 14px; font-weight: bold; padding: 10px;"
        "  background-color: #1f2240; color: #b8bde0; border-radius: 8px;"));
    mainLayout->addWidget(m_statusLabel);

    // ---- 按钮信号 ----
    connect(m_loginButton, &QPushButton::clicked,
            this, &MainWindow::onLoginClicked);
    connect(m_passwordLoginButton, &QPushButton::clicked,
            this, &MainWindow::onPasswordLoginClicked);
    connect(m_registerFaceButton, &QPushButton::clicked,
            this, &MainWindow::onRegisterFaceClicked);
    connect(m_registerUserButton, &QPushButton::clicked,
            this, &MainWindow::onRegisterNewUserClicked);
    connect(m_stopButton, &QPushButton::clicked,
            this, &MainWindow::onStopClicked);
}

void MainWindow::setLoginMode(bool faceMode)
{
    m_faceModeBtn->setChecked(faceMode);
    m_passwordModeBtn->setChecked(!faceMode);
    m_modeStack->setCurrentIndex(faceMode ? 1 : 0);

    // 相似度条仅在人脸模式下有意义
    m_similarityBar->setVisible(faceMode);
    m_similarityValue->setVisible(faceMode);
}

// ============================================================
// 按钮事件
// ============================================================

void MainWindow::onLoginClicked()
{
    QString username = m_usernameEdit->text().trimmed();
    if (username.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请输入用户名"));
        m_usernameEdit->setFocus();
        return;
    }

    // 重置控制器状态（若上次为 Success/Failed 则回到 Idle）
    m_controller->reset();

    // 启动人脸登录
    if (!m_controller->startFaceLogin(username)) {
        // startFaceLogin 内部已发射 loginFailed/errorOccurred 信号
        return;
    }
}

void MainWindow::onPasswordLoginClicked()
{
    QString username = m_usernameEdit->text().trimmed();
    QString password = m_passwordEdit->text();

    if (username.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请输入用户名"));
        m_usernameEdit->setFocus();
        return;
    }
    if (password.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请输入密码"));
        m_passwordEdit->setFocus();
        return;
    }

    // ---- AI 行为风控：行为式滑块验证码 ----
    // 替代传统字符验证码，结合 AI 模型判断拖拽行为是否为真人。
    BehaviorCaptcha captcha(this);
    if (captcha.exec() != QDialog::Accepted) {
        // 用户取消或未通过验证（疑似机器人），不发起登录
        return;
    }

    m_controller->reset();
    m_controller->startPasswordLogin(username, password);
}

void MainWindow::onStopClicked()
{
    m_controller->stop();
}

void MainWindow::onRegisterFaceClicked()
{
    QString username = m_usernameEdit->text().trimmed();
    if (username.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请输入用户名"));
        m_usernameEdit->setFocus();
        return;
    }

    m_controller->reset();
    m_controller->startFaceRegistration(username);
}

void MainWindow::onRegisterNewUserClicked()
{
    QString username = m_usernameEdit->text().trimmed();
    QString password = m_passwordEdit->text();

    if (username.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请输入用户名"));
        m_usernameEdit->setFocus();
        return;
    }
    if (password.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请输入密码"));
        m_passwordEdit->setFocus();
        return;
    }
    if (password.length() < 6) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("密码长度不能少于 6 位"));
        m_passwordEdit->setFocus();
        return;
    }

    auto reply = QMessageBox::question(
        this, QStringLiteral("确认注册"),
        QStringLiteral("即将注册新用户：\n用户名：%1\n\n注册后将自动启动人脸录入。\n是否继续？")
            .arg(username),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

    if (reply != QMessageBox::Yes)
        return;

    m_controller->reset();
    m_controller->registerNewUser(username, password);
}

void MainWindow::onUserAccountCreated(int userId, const QString &username)
{
    // 切换到人脸模式，引导用户录入人脸
    setLoginMode(true);

    m_statusLabel->setText(
        QStringLiteral("状态：账号创建成功（ID: %1，用户名：%2），请正对摄像头录入人脸...")
            .arg(userId)
            .arg(username));
    m_statusLabel->setStyleSheet(QStringLiteral(
        "font-size: 14px; font-weight: bold; padding: 10px;"
        "  background-color: #24304d; color: #8fb9ff; border-radius: 8px;"));
}

void MainWindow::onFaceRegistrationSuccess()
{
    m_statusLabel->setText(QStringLiteral("状态：人脸录入成功！"));
    m_statusLabel->setStyleSheet(QStringLiteral(
        "font-size: 14px; font-weight: bold; padding: 10px;"
        "  background-color: #123b2c; color: #27c08a; border-radius: 8px;"));
    QMessageBox::information(this, QStringLiteral("录入成功"),
                             QStringLiteral("人脸特征已成功保存到数据库！\n现在可以使用人脸识别登录了。"));
}

void MainWindow::onFaceRegistrationFailed(const QString &reason)
{
    m_statusLabel->setText(QStringLiteral("状态：人脸录入失败 - %1").arg(reason));
    m_statusLabel->setStyleSheet(QStringLiteral(
        "font-size: 14px; font-weight: bold; padding: 10px;"
        "  background-color: #3d1f24; color: #ff5f6d; border-radius: 8px;"));
}

// ============================================================
// 登录日志看板
// ============================================================

void MainWindow::openDashboard()
{
    if (!m_dashboard)
        m_dashboard = new LoginDashboard(this);

    m_dashboard->setData(m_controller->loginStats(),
                         m_controller->loginTrend(7),
                         m_controller->recentLogs(30));
    m_dashboard->exec();
}

// ============================================================
// LoginController 信号处理
// ============================================================

void MainWindow::onStateChanged(LoginController::State state)
{
    updateUiForState(state);
}

void MainWindow::onLoginSuccess(int userId, float similarity)
{
    QString statusText;
    QString dialogText;

    if (similarity >= 1.0f) {
        statusText = QStringLiteral("状态：登录成功！（用户ID: %1，方式：账号密码）").arg(userId);
        dialogText = QStringLiteral("欢迎回来！\n用户ID：%1\n登录方式：账号密码验证").arg(userId);
    } else {
        statusText = QStringLiteral("状态：登录成功！（用户ID: %1，相似度：%2，方式：人脸识别）")
                         .arg(userId)
                         .arg(similarity, 0, 'f', 2);
        dialogText = QStringLiteral("欢迎回来！\n用户ID：%1\n相似度：%2\n登录方式：人脸识别（活体校验通过）")
                         .arg(userId)
                         .arg(similarity, 0, 'f', 4);
    }

    m_statusLabel->setText(statusText);
    m_statusLabel->setStyleSheet(QStringLiteral(
        "font-size: 14px; font-weight: bold; padding: 10px;"
        "  background-color: #123b2c; color: #27c08a; border-radius: 8px;"));

    QMessageBox::information(this, QStringLiteral("登录成功"), dialogText);
}

void MainWindow::onLoginFailed(const QString &reason)
{
    m_statusLabel->setText(QStringLiteral("状态：登录失败 - %1").arg(reason));
    m_statusLabel->setStyleSheet(QStringLiteral(
        "font-size: 14px; font-weight: bold; padding: 10px;"
        "  background-color: #3d1f24; color: #ff5f6d; border-radius: 8px;"));
}

void MainWindow::onSimilarityUpdated(float similarity)
{
    // 余弦相似度 [-1, 1] → [0%, 100%]
    int percent = static_cast<int>(std::round(
        std::max(0.0f, similarity) * 100.0f));
    m_similarityBar->setValue(percent);
    m_similarityValue->setText(
        QStringLiteral("%1").arg(similarity, 0, 'f', 2));

    QString chunkColor;
    if (similarity >= 0.6f) {
        chunkColor = "#27c08a";
    } else if (similarity >= 0.3f) {
        chunkColor = "#f5a623";
    } else {
        chunkColor = "#ff5f6d";
    }
    m_similarityBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #2d2d44; border-radius: 9px; border: none; }"
        "QProgressBar::chunk { background-color: %1; border-radius: 9px; }")
        .arg(chunkColor));
}

void MainWindow::onErrorOccurred(const QString &error)
{
    statusBar()->showMessage(error, 5000);
}

void MainWindow::onVideoFrameReady(const cv::Mat &frame)
{
    if (frame.empty())
        return;

    cv::Mat rgb;
    cv::cvtColor(frame, rgb, cv::COLOR_BGR2RGB);

    QImage image(rgb.data, rgb.cols, rgb.rows,
                 static_cast<int>(rgb.step),
                 QImage::Format_RGB888);
    image = image.copy();

    QPixmap pixmap = QPixmap::fromImage(image).scaled(
        m_cameraLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);

    // 人脸处理中：叠加活体检测扫描动画
    if (m_faceProcessing)
        pixmap = applyScanOverlay(pixmap);

    m_cameraLabel->setPixmap(pixmap);
}

// ============================================================
// 活体检测扫描动画
// ============================================================

QPixmap MainWindow::applyScanOverlay(const QPixmap &source)
{
    if (source.isNull())
        return source;

    QPixmap out = source;
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);

    const int w = out.width();
    const int h = out.height();

    // 人脸引导框（居中）
    const QRectF guide(w * 0.22, h * 0.14, w * 0.56, h * 0.66);
    QPen guidePen(QColor(39, 192, 138, 210), 2);
    p.setPen(guidePen);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(guide, 14, 14);

    // 四角强调
    const int cl = 22;  // 角线长度
    p.setPen(QPen(QColor(39, 192, 138, 255), 3));
    p.drawLine(guide.topLeft(), guide.topLeft() + QPointF(cl, 0));
    p.drawLine(guide.topLeft(), guide.topLeft() + QPointF(0, cl));
    p.drawLine(guide.topRight(), guide.topRight() - QPointF(cl, 0));
    p.drawLine(guide.topRight(), guide.topRight() + QPointF(0, cl));
    p.drawLine(guide.bottomLeft(), guide.bottomLeft() + QPointF(cl, 0));
    p.drawLine(guide.bottomLeft(), guide.bottomLeft() - QPointF(0, cl));
    p.drawLine(guide.bottomRight(), guide.bottomRight() - QPointF(cl, 0));
    p.drawLine(guide.bottomRight(), guide.bottomRight() - QPointF(0, cl));

    // 移动扫描线
    m_scanlinePos += 5;
    const int scanY = m_scanlinePos % h;
    QLinearGradient grad(guide.left(), scanY, guide.right(), scanY);
    grad.setColorAt(0.0, QColor(39, 192, 138, 0));
    grad.setColorAt(0.5, QColor(39, 192, 138, 230));
    grad.setColorAt(1.0, QColor(39, 192, 138, 0));
    p.setPen(QPen(QBrush(grad), 3));
    p.drawLine(QPointF(guide.left() + 10, scanY),
               QPointF(guide.right() - 10, scanY));

    // 底部提示
    const QString text = QStringLiteral("活体检测中 · 请正对摄像头保持面部稳定");
    QFont f = p.font();
    f.setPointSize(11);
    f.setBold(true);
    p.setFont(f);
    QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(text);
    const QRectF textBg((w - tw) / 2.0 - 16, h - 48, tw + 32, 32);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 130));
    p.drawRoundedRect(textBg, 16, 16);
    p.setPen(Qt::white);
    p.drawText(textBg, Qt::AlignCenter, text);

    return out;
}

// ============================================================
// 辅助：根据状态更新 UI
// ============================================================

void MainWindow::updateUiForState(LoginController::State state)
{
    const bool busy = (state == LoginController::State::Capturing
                       || state == LoginController::State::Processing);
    m_faceProcessing = busy;

    switch (state) {
    case LoginController::State::Idle:
        m_statusLabel->setText(QStringLiteral("状态：等待操作..."));
        m_statusLabel->setStyleSheet(QStringLiteral(
            "font-size: 14px; font-weight: bold; padding: 10px;"
            "  background-color: #1f2240; color: #b8bde0; border-radius: 8px;"));
        m_loginButton->setEnabled(true);
        m_passwordLoginButton->setEnabled(true);
        m_registerFaceButton->setEnabled(true);
        m_registerUserButton->setEnabled(true);
        m_stopButton->setEnabled(false);
        m_usernameEdit->setEnabled(true);
        m_passwordEdit->setEnabled(true);
        m_passwordModeBtn->setEnabled(true);
        m_faceModeBtn->setEnabled(true);
        m_dashboardButton->setEnabled(true);
        m_cameraLabel->setText(QStringLiteral("摄像头未启动\n\n点击「开始刷脸登录」进行人脸识别"));
        m_cameraLabel->setPixmap(QPixmap());
        m_similarityBar->setValue(0);
        m_similarityValue->setText("0.00");
        break;

    case LoginController::State::Capturing:
        m_statusLabel->setText(QStringLiteral("状态：正在启动摄像头，加载模型..."));
        m_statusLabel->setStyleSheet(QStringLiteral(
            "font-size: 14px; font-weight: bold; padding: 10px;"
            "  background-color: #3d2f15; color: #f5a623; border-radius: 8px;"));
        setBusyUi();
        break;

    case LoginController::State::Processing:
        m_statusLabel->setText(QStringLiteral("状态：正在识别...请正对摄像头"));
        m_statusLabel->setStyleSheet(QStringLiteral(
            "font-size: 14px; font-weight: bold; padding: 10px;"
            "  background-color: #1f2c4d; color: #8fb9ff; border-radius: 8px;"));
        setBusyUi();
        break;

    case LoginController::State::Success:
        m_loginButton->setEnabled(true);
        m_passwordLoginButton->setEnabled(true);
        m_registerFaceButton->setEnabled(true);
        m_registerUserButton->setEnabled(true);
        m_stopButton->setEnabled(false);
        m_usernameEdit->setEnabled(true);
        m_passwordEdit->setEnabled(true);
        m_passwordModeBtn->setEnabled(true);
        m_faceModeBtn->setEnabled(true);
        break;

    case LoginController::State::Failed:
        m_loginButton->setEnabled(true);
        m_passwordLoginButton->setEnabled(true);
        m_registerFaceButton->setEnabled(true);
        m_registerUserButton->setEnabled(true);
        m_stopButton->setEnabled(false);
        m_usernameEdit->setEnabled(true);
        m_passwordEdit->setEnabled(true);
        m_passwordModeBtn->setEnabled(true);
        m_faceModeBtn->setEnabled(true);
        break;
    }
}

void MainWindow::setBusyUi()
{
    m_loginButton->setEnabled(false);
    m_passwordLoginButton->setEnabled(false);
    m_registerFaceButton->setEnabled(false);
    m_registerUserButton->setEnabled(false);
    m_stopButton->setEnabled(true);
    m_usernameEdit->setEnabled(false);
    m_passwordEdit->setEnabled(false);
    m_passwordModeBtn->setEnabled(false);
    m_faceModeBtn->setEnabled(false);
    m_dashboardButton->setEnabled(false);
}
