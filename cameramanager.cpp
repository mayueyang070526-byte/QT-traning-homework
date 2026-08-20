#include "cameramanager.h"

#include <QDebug>

// ============================================================
// 构造 / 析构
// ============================================================

CameraManager::CameraManager(QObject *parent)
    : QObject(parent)
{
    // 注册元类型，使 frameReady 在跨线程队列连接时也能正确传递 cv::Mat
    qRegisterMetaType<cv::Mat>();
}

CameraManager::~CameraManager()
{
    stop();
    // m_camera / m_session / m_sink 均以 this 为父对象，自动释放
}

// ============================================================
// 摄像头列表
// ============================================================

QList<QCameraDevice> CameraManager::availableCameras()
{
    return QMediaDevices::videoInputs();
}

// ============================================================
// 启动 / 停止
// ============================================================

bool CameraManager::start()
{
    const QList<QCameraDevice> cameras = availableCameras();
    if (cameras.isEmpty()) {
        emit errorOccurred(QStringLiteral("未检测到可用摄像头"));
        return false;
    }
    return start(cameras.first());
}

bool CameraManager::start(const QCameraDevice &device)
{
    // 已在采集则先停止，避免重复启动
    if (m_camera && m_camera->isActive())
        m_camera->stop();

    // 创建摄像头对象（仅创建一次，之后复用并切换设备）
    if (!m_camera) {
        m_camera = new QCamera(device, this);
        // 转发状态与错误信号
        connect(m_camera, &QCamera::activeChanged,
                this, &CameraManager::stateChanged);
        connect(m_camera, &QCamera::errorOccurred,
                this, [this](QCamera::Error, const QString &err) {
                    emit errorOccurred(err);
                });
    } else {
        m_camera->setCameraDevice(device);
    }

    // 创建采集会话（仅一次）
    if (!m_session) {
        m_session = new QMediaCaptureSession(this);
        m_session->setCamera(m_camera);
    }

    // 创建视频接收端（仅一次）并连接帧信号
    if (!m_sink) {
        m_sink = new QVideoSink(this);
        m_session->setVideoSink(m_sink);
        connect(m_sink, &QVideoSink::videoFrameChanged,
                this, &CameraManager::onVideoFrameChanged);
    }

    m_camera->start();

    // 检查是否因硬件/权限问题启动失败
    if (m_camera->error() != QCamera::NoError) {
        emit errorOccurred(m_camera->errorString());
        return false;
    }
    return true;
}

void CameraManager::stop()
{
    if (m_camera && m_camera->isActive())
        m_camera->stop();
}

bool CameraManager::isActive() const
{
    return m_camera && m_camera->isActive();
}

// ============================================================
// 视频帧回调与转换
// ============================================================

void CameraManager::onVideoFrameChanged(const QVideoFrame &frame)
{
    if (!frame.isValid())
        return;

    // QVideoFrame 为隐式共享，拷贝一份以便非 const 地 map 访问像素
    QVideoFrame local = frame;
    const cv::Mat mat = convertToBgrMat(local);

    if (!mat.empty())
        emit frameReady(mat);
}

cv::Mat CameraManager::convertToBgrMat(QVideoFrame &frame) const
{
    const auto fmt = frame.pixelFormat();
    const int w = frame.width();
    const int h = frame.height();
    if (w <= 0 || h <= 0)
        return {};

    cv::Mat out;

    switch (fmt) {
    // ---- 32 位打包格式（小端内存字节序 BGRA） ----
    // XRGB8888 / ARGB8888 在内存中均为 B G R (A/X) => BGRA
    case QVideoFrameFormat::Format_XRGB8888:
    case QVideoFrameFormat::Format_ARGB8888:
    case QVideoFrameFormat::Format_ARGB8888_Premultiplied: {
        if (!frame.map(QVideoFrame::ReadOnly))
            return {};
        // 零拷贝视图：直接引用映射缓冲构造 4 通道 Mat
        cv::Mat bgra(h, w, CV_8UC4, frame.bits(0), frame.bytesPerLine(0));
        cv::cvtColor(bgra, out, cv::COLOR_BGRA2BGR);  // 去除 Alpha，得到 BGR
        frame.unmap();
        break;
    }

    // ABGR8888 在内存中为 R G B A => RGBA
    case QVideoFrameFormat::Format_ABGR8888: {
        if (!frame.map(QVideoFrame::ReadOnly))
            return {};
        cv::Mat rgba(h, w, CV_8UC4, frame.bits(0), frame.bytesPerLine(0));
        cv::cvtColor(rgba, out, cv::COLOR_RGBA2BGR);
        frame.unmap();
        break;
    }

    // ---- 其它格式（YUV / 单通道等）：通过 QImage 中转，保证正确性 ----
    default: {
        QImage img = frame.toImage();   // 内部按需 map，返回独立 QImage
        if (img.isNull())
            return {};

        if (img.format() == QImage::Format_RGB32
            || img.format() == QImage::Format_ARGB32
            || img.format() == QImage::Format_ARGB32_Premultiplied) {
            // QImage 的 RGB32/ARGB32 在小端下为 BGRA
            cv::Mat bgra(img.height(), img.width(), CV_8UC4,
                         img.bits(), img.bytesPerLine());
            cv::cvtColor(bgra, out, cv::COLOR_BGRA2BGR);
        } else {
            // 统一转为 RGB888 后再转 BGR
            QImage rgb = img.convertToFormat(QImage::Format_RGB888);
            cv::Mat tmp(rgb.height(), rgb.width(), CV_8UC3,
                        rgb.bits(), rgb.bytesPerLine());
            cv::cvtColor(tmp, out, cv::COLOR_RGB2BGR);
        }
        break;
    }
    }

    return out;
}
