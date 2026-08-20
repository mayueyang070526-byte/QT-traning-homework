#ifndef CAMERAMANAGER_H
#define CAMERAMANAGER_H

#include <QObject>
#include <QCamera>
#include <QMediaCaptureSession>
#include <QVideoSink>
#include <QVideoFrame>
#include <QVideoFrameFormat>
#include <QCameraDevice>
#include <QMediaDevices>
#include <QList>
#include <QImage>
#include <QString>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// 注册 cv::Mat 为 Qt 元类型，使 frameReady 信号支持跨线程队列连接
Q_DECLARE_METATYPE(cv::Mat)

/**
 * @brief 摄像头管理类
 *
 * 基于 Qt6 Multimedia（QCamera + QVideoSink）采集实时视频帧，
 * 并将 QVideoFrame 高效转换为 OpenCV 的 cv::Mat（BGR 通道）。
 * 每完成一帧转换即发射 frameReady 信号。
 *
 * 采集管线：QCamera → QMediaCaptureSession → QVideoSink → videoFrameChanged
 *           → convertToBgrMat() → frameReady(cv::Mat)
 *
 * 转换策略（兼顾效率与正确性）：
 *  - 32 位打包格式（XRGB8888 / ARGB8888 / ABGR8888 等）：
 *    直接以零拷贝视图包装映射缓冲为 4 通道 cv::Mat，再 cvtColor 去掉
 *    Alpha 得到 BGR。此处仅产生 1 次不可避免的通道压缩拷贝。
 *  - 其它格式（NV12 / YUV420P 等 YUV）：
 *    通过 QVideoFrame::toImage() 中转，保证正确性。
 */
class CameraManager : public QObject
{
    Q_OBJECT

public:
    explicit CameraManager(QObject *parent = nullptr);
    ~CameraManager() override;

    CameraManager(const CameraManager &) = delete;
    CameraManager &operator=(const CameraManager &) = delete;

    /// 获取系统可用摄像头设备列表
    static QList<QCameraDevice> availableCameras();

    /// 启动默认（第一个）摄像头采集
    bool start();

    /// 启动指定摄像头采集
    bool start(const QCameraDevice &device);

    /// 停止采集
    void stop();

    /// 当前是否正在采集
    bool isActive() const;

signals:
    /**
     * @brief 新帧转换完成（BGR 三通道 cv::Mat）
     *
     * 该 Mat 独立拥有数据（经 cvtColor 或 toImage 产生），
     * 接收方可安全保留，无需 clone。
     */
    void frameReady(const cv::Mat &frame);

    /// 采集状态变化（true=已开始，false=已停止）
    void stateChanged(bool active);

    /// 摄像头/转换错误信息
    void errorOccurred(const QString &error);

private slots:
    /// QVideoSink 新帧回调
    void onVideoFrameChanged(const QVideoFrame &frame);

private:
    /// 将已传入的 QVideoFrame 转换为 BGR cv::Mat（内部按需 map/unmap）
    cv::Mat convertToBgrMat(QVideoFrame &frame) const;

    QCamera *m_camera = nullptr;
    QMediaCaptureSession *m_session = nullptr;
    QVideoSink *m_sink = nullptr;
};

#endif // CAMERAMANAGER_H
