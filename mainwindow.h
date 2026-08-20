#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QProgressBar>
#include <QButtonGroup>
#include <QStackedWidget>

#include "logincontroller.h"

class LoginDashboard;

// cv::Mat 的 Q_DECLARE_METATYPE 已在 cameramanager.h 中声明

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

/**
 * @brief 主窗口：集成人脸识别登录界面
 *
 * 界面布局（分段式登录方式切换）：
 *   +------------------------------------------+
 *   |  标题栏：多模态登录系统      [登录日志看板] |
 *   +------------------------------------------+
 *   |  用户名: [____________]                   |
 *   +------------------------------------------+
 *   |  [ 账号密码登录 ]  [ 人脸识别登录 ]        |
 *   +------------------------------------------+
 *   |  QStackedWidget:                          |
 *   |    密码页：密码输入 + 登录/注册按钮         |
 *   |    人脸页：摄像头画面 + 刷脸/录入/停止      |
 *   +------------------------------------------+
 *   |  相似度进度条 + 数值 + 状态文字             |
 *   +------------------------------------------+
 *
 * 线程安全保证：
 *   - 所有耗时操作（数据库查询、AI 推理）均在子线程执行
 *   - 界面更新全部通过信号槽在 UI 线程中进行
 *   - 摄像头帧通过 videoFrameReady 信号（直连，主线程内）传递到 onVideoFrameReady
 */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    /// "开始刷脸登录"按钮点击
    void onLoginClicked();

    /// "密码登录"按钮点击
    void onPasswordLoginClicked();

    /// "停止"按钮点击
    void onStopClicked();

    /// "录入人脸"按钮点击（为已存在用户补充录入人脸）
    void onRegisterFaceClicked();

    /// "注册新用户"按钮点击（创建账号 + 录入人脸）
    void onRegisterNewUserClicked();

    /// 新用户账号创建成功（即将开始人脸录入）
    void onUserAccountCreated(int userId, const QString &username);

    /// LoginController 状态变化 → 更新界面提示文字和按钮状态
    void onStateChanged(LoginController::State state);

    /// 登录成功 → 弹窗提示
    void onLoginSuccess(int userId, float similarity);

    /// 登录失败 → 更新状态文字
    void onLoginFailed(const QString &reason);

    /// 人脸录入成功 → 弹窗提示
    void onFaceRegistrationSuccess();

    /// 人脸录入失败 → 更新状态文字
    void onFaceRegistrationFailed(const QString &reason);

    /// 实时相似度更新 → 更新进度条和数值
    void onSimilarityUpdated(float similarity);

    /// 非致命错误 → 状态栏显示
    void onErrorOccurred(const QString &error);

    /// 摄像头帧到达 → 在 QLabel 中显示画面（叠加活体检测扫描动画）
    void onVideoFrameReady(const cv::Mat &frame);

    /// 打开登录日志可视化仪表盘
    void openDashboard();

private:
    /// 构建 UI 控件（在构造函数中调用）
    void setupUi();

    /// 根据当前状态更新按钮 enabled / 状态文字
    void updateUiForState(LoginController::State state);

    /// 设置所有按钮为「忙碌」禁用状态（Capturing / Processing 共用）
    void setBusyUi();

    /// 切换登录方式（false=密码，true=人脸）
    void setLoginMode(bool faceMode);

    /// 在摄像头画面上叠加活体检测扫描动画与提示
    QPixmap applyScanOverlay(const QPixmap &source);

    Ui::MainWindow *ui;  ///< Qt Designer 生成的 UI 对象

    // ---- 顶部标题栏 ----
    QPushButton *m_dashboardButton;  ///< 打开登录日志看板

    // ---- 共享输入区 ----
    QLineEdit *m_usernameEdit;   ///< 用户名输入框（两种方式共用）

    // ---- 登录方式切换 ----
    QButtonGroup *m_modeGroup;         ///< 互斥按钮组
    QPushButton *m_passwordModeBtn;    ///< "账号密码登录"切换按钮
    QPushButton *m_faceModeBtn;        ///< "人脸识别登录"切换按钮
    QStackedWidget *m_modeStack;       ///< 两种登录方式的堆叠面板

    // ---- 密码登录页 ----
    QLineEdit *m_passwordEdit;         ///< 密码输入框
    QPushButton *m_passwordLoginButton; ///< "密码登录"按钮
    QPushButton *m_registerUserButton;  ///< "注册新用户"按钮

    // ---- 人脸登录页 ----
    QLabel *m_cameraLabel;             ///< 摄像头画面显示区
    QPushButton *m_loginButton;        ///< "开始刷脸登录"按钮
    QPushButton *m_registerFaceButton; ///< "录入人脸"按钮
    QPushButton *m_stopButton;         ///< "停止"按钮
    QProgressBar *m_similarityBar;     ///< 相似度进度条
    QLabel *m_similarityValue;         ///< 相似度数值标签

    // ---- 底部状态 ----
    QLabel *m_statusLabel;       ///< 状态提示文字

    // ---- 业务逻辑 ----
    LoginController *m_controller;  ///< 登录流程控制器
    LoginDashboard *m_dashboard = nullptr;  ///< 登录日志看板（懒加载）

    // ---- 活体检测扫描动画状态 ----
    bool m_faceProcessing = false;  ///< 是否处于人脸处理中（叠加动画）
    int m_scanlinePos = 0;          ///< 扫描线当前位置
};

#endif // MAINWINDOW_H
