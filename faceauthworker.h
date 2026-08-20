#ifndef FACEAUTHWORKER_H
#define FACEAUTHWORKER_H

#include <QThread>
#include <QMutex>
#include <QWaitCondition>
#include <QString>
#include <QElapsedTimer>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect.hpp>

// ONNX Runtime C++ API 头文件（header-only，包含内联实现）
#include <onnxruntime_cxx_api.h>

#include <vector>
#include <queue>
#include <memory>

// 注意：Q_DECLARE_METATYPE(cv::Mat) 已在 cameramanager.h 中声明，
// 此处不再重复声明以避免链接错误（重复符号）。

/**
 * @brief 离线人脸认证工作线程
 *
 * 继承 QThread，在子线程中完成以下流程：
 *   1. 初始化 ONNX Runtime 环境
 *   2. 加载 FaceNet .onnx 模型
 *   3. 加载 OpenCV Haar 级联分类器（人脸检测）
 *   4. 循环等待 processFrame 投递的图像帧
 *   5. 对每帧执行：人脸检测 → 人脸裁剪 → 特征提取（ONNX 推理）→ 余弦相似度比对
 *   6. 通过 authResult 信号将认证结果回传主线程
 *
 * 线程模型：
 *   - 主线程调用 processFrame() 将帧放入线程安全队列，立即返回
 *   - 子线程 run() 循环从队列取帧并处理，确保 ONNX 推理不阻塞 UI
 *
 * 安全约束：
 *   - 本类严禁在子线程中操作任何 Qt UI 控件
 *   - 模型加载失败或推理异常时发射 errorOccurred 信号并安全退出
 */
class FaceAuthWorker : public QThread
{
    Q_OBJECT

public:
    explicit FaceAuthWorker(QObject *parent = nullptr);
    ~FaceAuthWorker() override;

    FaceAuthWorker(const FaceAuthWorker &) = delete;
    FaceAuthWorker &operator=(const FaceAuthWorker &) = delete;

    // ---- 配置接口（须在 start() 之前调用） ----

    /// 设置 FaceNet ONNX 模型文件路径
    void setModelPath(const QString &path);

    /// 设置 Haar 级联分类器 XML 文件路径
    void setHaarCascadePath(const QString &path);

    /// 设置认证通过阈值（余弦相似度，默认 0.6）
    void setThreshold(float threshold);

    /// 设置数据库中已注册的特征向量（用于比对）
    void setDatabaseFeature(const std::vector<float> &feature);

    /**
     * @brief 设置/取消注册模式
     *
     * 注册模式下，检测到人脸后发射 featureExtracted 信号（携带特征向量），
     * 而非 authResult 信号（相似度比对结果）。
     */
    void setRegistrationMode(bool enabled);

public slots:
    /**
     * @brief 接收一帧图像，放入处理队列
     *
     * 线程安全：加锁后入队并唤醒子线程，立即返回。
     * 队列仅保留最新帧，避免积压导致延迟。
     */
    void processFrame(const cv::Mat &frame);

    /// 请求线程安全停止
    void stop();

signals:
    /**
     * @brief 认证结果
     * @param success 是否通过认证（相似度 >= 阈值）
     * @param similarity 与数据库特征的余弦相似度
     */
    void authResult(bool success, float similarity);

    /**
     * @brief 人脸特征提取完成（录入模式）
     *
     * 当 setRegistrationMode(true) 时，检测到人脸后发射此信号，
     * 携带 512 维特征向量，供 LoginController 保存到数据库。
     */
    void featureExtracted(const std::vector<float> &feature);

    /// 模型/分类器加载或推理过程中发生错误
    void errorOccurred(const QString &error);

    /// 模型和分类器加载成功，已就绪
    void modelLoaded();

protected:
    /// 子线程入口：初始化 ONNX Runtime，加载模型，循环处理帧
    void run() override;

private:
    // ---- 配置参数 ----
    QString m_modelPath;           ///< FaceNet ONNX 模型路径
    QString m_haarCascadePath;     ///< Haar 级联分类器 XML 路径
    float m_threshold;             ///< 认证阈值

    // ---- 帧队列（线程安全） ----
    QMutex m_queueMutex;
    QWaitCondition m_queueCond;
    std::queue<cv::Mat> m_frameQueue;
    bool m_stopped;

    // ---- 数据库特征（受互斥锁保护） ----
    QMutex m_featureMutex;
    std::vector<float> m_dbFeature;

    // ---- 注册模式标志 ----
    bool m_registrationMode = false;  ///< true=录入特征，false=认证比对

    // ---- 帧率节流 ----
    QElapsedTimer m_lastProcessTimer;  ///< 上次推理时间戳
    static constexpr int MIN_FRAME_INTERVAL_MS = 100;  ///< 最小帧间隔 100ms (≤10 FPS)

    // ---- 内部处理方法 ----

    /**
     * @brief 人脸检测 + 特征提取 + 相似度比对
     * @param frame 输入帧（BGR）
     * @param session ONNX Runtime 会话
     * @param memInfo 内存信息（CPU）
     * @param inputNames 模型输入名称数组
     * @param outputNames 模型输出名称数组
     * @param inputShape 模型输入形状
     * @param cascade Haar 级联分类器
     */
    void processOneFrame(const cv::Mat &frame,
                         Ort::Session &session,
                         const Ort::MemoryInfo &memInfo,
                         const char *inputNames[],
                         const char *outputNames[],
                         const std::vector<int64_t> &inputShape,
                         cv::CascadeClassifier &cascade);

    /**
     * @brief 对人脸区域执行 ONNX 推理，提取 512 维特征向量
     * @param faceImg 人脸图像（BGR）
     * @param session ONNX 会话
     * @param memInfo 内存信息
     * @param inputNames 输入名称
     * @param outputNames 输出名称
     * @param inputShape 输入形状 [N, C, H, W]
     * @return 512 维特征向量（未归一化）
     */
    std::vector<float> extractFeature(const cv::Mat &faceImg,
                                       Ort::Session &session,
                                       const Ort::MemoryInfo &memInfo,
                                       const char *inputNames[],
                                       const char *outputNames[],
                                       const std::vector<int64_t> &inputShape);

    /**
     * @brief 人脸预处理：resize → BGR2RGB → 归一化到 [-1,1] → HWC 转为 CHW
     * @param faceImg 人脸 BGR 图像
     * @param inputH 模型期望高度
     * @param inputW 模型期望宽度
     * @return CHW 布局的 float 向量
     */
    std::vector<float> preprocessFace(const cv::Mat &faceImg,
                                      int inputH, int inputW);

    /**
     * @brief 计算两个特征向量的余弦相似度
     * @return 余弦相似度 [-1, 1]
     */
    static float cosineSimilarity(const std::vector<float> &a,
                                  const std::vector<float> &b);
};

// 注册 std::vector<float> 元类型，使其可用于 Qt 信号槽的队列连接
Q_DECLARE_METATYPE(std::vector<float>)

#endif // FACEAUTHWORKER_H
