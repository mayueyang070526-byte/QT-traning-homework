#include "faceauthworker.h"

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryFile>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cstring>

// ============================================================
// 构造 / 析构
// ============================================================

FaceAuthWorker::FaceAuthWorker(QObject *parent)
    : QThread(parent)
    , m_threshold(0.6f)
    , m_stopped(false)
{
    // 默认从 Qt 资源系统加载模型和分类器（已内嵌到可执行文件中）
    m_modelPath = QStringLiteral(":/models/facenet.onnx");
    m_haarCascadePath = QStringLiteral(":/models/haarcascade_frontalface_alt2.xml");
}

FaceAuthWorker::~FaceAuthWorker()
{
    stop();
    if (isRunning())
        wait(3000);  // 最多等待 3 秒
}

// ============================================================
// 配置接口
// ============================================================

void FaceAuthWorker::setModelPath(const QString &path)
{
    m_modelPath = path;
}

void FaceAuthWorker::setHaarCascadePath(const QString &path)
{
    m_haarCascadePath = path;
}

void FaceAuthWorker::setThreshold(float threshold)
{
    m_threshold = threshold;
}

void FaceAuthWorker::setDatabaseFeature(const std::vector<float> &feature)
{
    QMutexLocker locker(&m_featureMutex);
    m_dbFeature = feature;
}

void FaceAuthWorker::setRegistrationMode(bool enabled)
{
    QMutexLocker locker(&m_featureMutex);
    m_registrationMode = enabled;
}

// ============================================================
// 槽：接收帧 / 停止
// ============================================================

void FaceAuthWorker::processFrame(const cv::Mat &frame)
{
    if (frame.empty())
        return;

    QMutexLocker locker(&m_queueMutex);

    // 仅保留最新帧：丢弃队列中积压的旧帧，避免延迟累积
    while (!m_frameQueue.empty())
        m_frameQueue.pop();

    // clone 确保数据独立，防止发送方缓冲被复用
    m_frameQueue.push(frame.clone());

    m_queueCond.wakeOne();  // 唤醒子线程处理
}

void FaceAuthWorker::stop()
{
    {
        QMutexLocker locker(&m_queueMutex);
        m_stopped = true;
    }
    m_queueCond.wakeAll();  // 唤醒可能在等待的线程
}

// ============================================================
// 子线程入口：初始化 ONNX Runtime + 模型加载 + 帧处理循环
// ============================================================

void FaceAuthWorker::run()
{
    // ========================================================
    // 第一步：创建 ONNX Runtime 环境（Ort::Env）
    //
    // Ort::Env 是 ONNX Runtime 的全局环境对象，所有 Session 都依赖它。
    // 构造参数：
    //   - logging_level: 日志级别，ORT_LOGGING_LEVEL_WARNING 表示只输出警告及以上
    //   - logid: 日志标识符，用于区分不同模块的日志
    // Env 必须在所有 Session 之前创建，且其生命周期需覆盖所有 Session。
    // ========================================================
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "FaceAuthWorker");

    // ========================================================
    // 第二步：配置会话选项（Ort::SessionOptions）
    //
    // SessionOptions 控制推理引擎的行为：
    //   - SetIntraOpNumThreads: 设置算子内并行线程数（CPU 推理建议 1-4）
    //   - SetGraphOptimizationLevel: 图优化级别
    //     ORT_ENABLE_ALL 启用所有优化（算子融合、常量折叠等）
    // ========================================================
    Ort::SessionOptions sessionOpts;
    sessionOpts.SetIntraOpNumThreads(2);
    sessionOpts.SetGraphOptimizationLevel(ORT_ENABLE_ALL);

    // ========================================================
    // 第三步：加载 ONNX 模型（Ort::Session）
    //
    // 支持两种加载方式：
    //   1. Qt 资源路径（":/models/facenet.onnx"）→ 从内存加载
    //   2. 外部文件路径 → 从文件加载
    //
    // 从内存加载使用 Ort::Session(env, data, size, opts) 构造函数，
    // ONNX Runtime 内部会拷贝模型数据，因此 QByteArray 生命周期安全。
    // ========================================================

    Ort::Session session(nullptr);  // 先创建空 Session，稍后赋值
    QByteArray modelData;  // 必须在 session 之前声明，保证生命周期

    try {
        if (m_modelPath.startsWith(QStringLiteral(":/"))) {
            // ---- 从 Qt 资源系统加载（内存模式） ----
            QFile modelFile(m_modelPath);
            if (!modelFile.open(QIODevice::ReadOnly)) {
                emit errorOccurred(QStringLiteral("无法打开模型资源: %1").arg(m_modelPath));
                return;
            }
            modelData = modelFile.readAll();
            modelFile.close();

            if (modelData.isEmpty()) {
                emit errorOccurred(QStringLiteral("模型资源为空: %1").arg(m_modelPath));
                return;
            }

            qDebug() << "从资源加载模型:" << m_modelPath
                     << "大小:" << modelData.size() << "bytes";

            // 使用内存缓冲创建 ONNX Session
            session = Ort::Session(env, modelData.constData(),
                                   static_cast<size_t>(modelData.size()),
                                   sessionOpts);
        } else {
            // ---- 从外部文件加载（文件模式） ----
            if (!QFileInfo::exists(m_modelPath)) {
                emit errorOccurred(QStringLiteral("模型文件不存在: %1").arg(m_modelPath));
                return;
            }
#ifdef _WIN32
            std::wstring wpath = m_modelPath.toStdWString();
            session = Ort::Session(env, wpath.c_str(), sessionOpts);
#else
            std::string upath = m_modelPath.toStdString();
            session = Ort::Session(env, upath.c_str(), sessionOpts);
#endif
        }
    } catch (const Ort::Exception &e) {
        emit errorOccurred(QStringLiteral("ONNX 模型加载失败: %1").arg(e.what()));
        return;
    }

    // ========================================================
    // 第四步：查询模型输入/输出名称
    //
    // ONNX 模型的输入输出名称由模型定义决定，不同 FaceNet 实现可能不同
    // （常见输入名: "input", "input.1"；输出名: "output", "embedding"）。
    //
    // 使用 Session::GetInputNameAllocated() 获取名称：
    //   - 返回 AllocatedStringPtr（智能指针，自动释放）
    //   - 必须保持其生命周期到 Run() 调用结束
    //
    // Ort::AllocatorWithDefaultOptions 是 ONNX Runtime 默认内存分配器。
    // ========================================================
    Ort::AllocatorWithDefaultOptions allocator;

    auto inputNameAllocated = session.GetInputNameAllocated(0, allocator);
    auto outputNameAllocated = session.GetOutputNameAllocated(0, allocator);

    // 提取原始 C 字符串指针，用于后续 Run() 调用
    const char *inputNames[] = {inputNameAllocated.get()};
    const char *outputNames[] = {outputNameAllocated.get()};

    // ========================================================
    // 第五步：查询模型输入形状（自适应不同 FaceNet 尺寸）
    //
    // 通过 Session::GetInputTypeInfo() 获取输入类型信息：
    //   TypeInfo → GetTensorTypeAndShapeInfo() → GetShape()
    //
    // FaceNet 典型输入形状: [1, 3, 160, 160] 或 [-1, 3, 112, 112]
    // 若某维度为 -1（动态），使用默认值替换。
    // ========================================================
    auto inputTypeInfo = session.GetInputTypeInfo(0);
    auto inputTensorInfo = inputTypeInfo.GetTensorTypeAndShapeInfo();
    auto inputShape = inputTensorInfo.GetShape();

    // 处理动态维度（-1 表示动态）
    if (inputShape.size() >= 1 && inputShape[0] == -1)
        inputShape[0] = 1;  // batch size = 1
    if (inputShape.size() >= 2 && inputShape[1] == -1)
        inputShape[1] = 3;  // RGB 3 通道
    if (inputShape.size() >= 3 && inputShape[2] == -1)
        inputShape[2] = 160;  // 默认高度
    if (inputShape.size() >= 4 && inputShape[3] == -1)
        inputShape[3] = 160;  // 默认宽度

    // ========================================================
    // 第六步：创建 CPU 内存描述信息（Ort::MemoryInfo）
    //
    // MemoryInfo 描述张量数据所在的内存位置：
    //   - OrtArenaAllocator: 使用 arena 内存分配器
    //   - OrtMemTypeDefault: 默认内存类型（CPU 内存）
    //
    // 后续 CreateTensor() 需要此对象来确认数据所在设备。
    // ========================================================
    auto memInfo = Ort::MemoryInfo::CreateCpu(
        OrtArenaAllocator, OrtMemTypeDefault);

    // ========================================================
    // 第七步：加载 Haar 级联分类器
    //
    // 支持两种加载方式：
    //   1. Qt 资源路径（":/models/..."）→ 从资源读取到临时文件再加载
    //   2. 外部文件路径 → 直接加载
    // ========================================================
    cv::CascadeClassifier cascade;
    QString haarPath = m_haarCascadePath;
    QTemporaryFile tempHaar;

    if (haarPath.startsWith(QStringLiteral(":/"))) {
        // 从 Qt 资源读取 Haar 分类器 XML
        QFile haarFile(haarPath);
        if (!haarFile.open(QIODevice::ReadOnly)) {
            emit errorOccurred(QStringLiteral("无法打开 Haar 分类器资源: %1").arg(haarPath));
            return;
        }
        QByteArray haarData = haarFile.readAll();
        haarFile.close();

        // 写入临时文件供 OpenCV 加载
        tempHaar.setAutoRemove(true);
        if (!tempHaar.open()) {
            emit errorOccurred(QStringLiteral("无法创建临时文件"));
            return;
        }
        tempHaar.write(haarData);
        tempHaar.close();
        haarPath = tempHaar.fileName();
    }

    if (!cascade.load(haarPath.toStdString())) {
        emit errorOccurred(QStringLiteral("Haar 级联分类器加载失败: %1").arg(m_haarCascadePath));
        return;
    }

    // 模型和分类器均已就绪
    emit modelLoaded();

    // 初始化帧率节流计时器
    m_lastProcessTimer.start();

    // ========================================================
    // 第八步：帧处理主循环
    //
    // 从线程安全队列中取帧，执行完整的认证流程。
    // ========================================================
    while (!m_stopped) {
        cv::Mat frame;

        // --- 等待新帧 ---
        {
            QMutexLocker locker(&m_queueMutex);
            while (m_frameQueue.empty() && !m_stopped)
                m_queueCond.wait(&m_queueMutex);

            if (m_stopped)
                break;

            frame = m_frameQueue.front();
            m_frameQueue.pop();
        }

        if (frame.empty())
            continue;

        // --- 帧率节流：距上次推理不足 100ms 则跳过（≤10 FPS） ---
        if (m_lastProcessTimer.elapsed() < MIN_FRAME_INTERVAL_MS)
            continue;

        m_lastProcessTimer.restart();

        // --- 执行人脸检测 + 特征提取 + 相似度比对 ---
        try {
            processOneFrame(frame, session, memInfo,
                            inputNames, outputNames,
                            inputShape, cascade);
        } catch (const Ort::Exception &e) {
            emit errorOccurred(QStringLiteral("推理异常: %1").arg(e.what()));
        } catch (const cv::Exception &e) {
            emit errorOccurred(QStringLiteral("OpenCV 异常: %1").arg(e.what()));
        }
    }
}

// ============================================================
// 单帧处理：人脸检测 → 特征提取 → 相似度比对
// ============================================================

void FaceAuthWorker::processOneFrame(const cv::Mat &frame,
                                     Ort::Session &session,
                                     const Ort::MemoryInfo &memInfo,
                                     const char *inputNames[],
                                     const char *outputNames[],
                                     const std::vector<int64_t> &inputShape,
                                     cv::CascadeClassifier &cascade)
{
    // ---- 人脸检测（Haar 级联分类器） ----
    // 转灰度图 + 直方图均衡化，提升检测鲁棒性
    cv::Mat gray;
    cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
    cv::equalizeHist(gray, gray);

    std::vector<cv::Rect> faces;
    // 优化: scaleFactor 1.1→1.2 减少金字塔层数, minNeighbors 5→3 加速检测
    cascade.detectMultiScale(gray, faces, 1.2, 3, 0,
                             cv::Size(60, 60));

    // 未检测到人脸：返回认证失败
    if (faces.empty()) {
        emit authResult(false, 0.0f);
        return;
    }

    // 选取最大人脸（按面积）
    auto largest = std::max_element(faces.begin(), faces.end(),
        [](const cv::Rect &a, const cv::Rect &b) {
            return a.area() < b.area();
        });

    // 确保人脸区域不越界
    cv::Rect faceRect = *largest & cv::Rect(0, 0, frame.cols, frame.rows);
    cv::Mat faceImg = frame(faceRect);

    // ---- 人脸预处理 + ONNX 特征提取 ----
    std::vector<float> feature = extractFeature(
        faceImg, session, memInfo, inputNames, outputNames, inputShape);

    if (feature.empty()) {
        emit errorOccurred(QStringLiteral("特征提取失败，输出为空"));
        return;
    }

    // ---- 检查是否为注册模式 ----
    bool registrationMode;
    {
        QMutexLocker locker(&m_featureMutex);
        registrationMode = m_registrationMode;
    }

    if (registrationMode) {
        // 注册模式：发射特征向量，不做相似度比对
        emit featureExtracted(feature);
        return;
    }

    // ---- 获取数据库特征 ----
    std::vector<float> dbFeature;
    {
        QMutexLocker locker(&m_featureMutex);
        dbFeature = m_dbFeature;
    }

    if (dbFeature.empty()) {
        emit errorOccurred(QStringLiteral("未设置数据库特征向量"));
        return;
    }

    // ---- 余弦相似度计算 ----
    float similarity = cosineSimilarity(feature, dbFeature);

    // ---- 判定并发射结果 ----
    bool success = similarity >= m_threshold;
    emit authResult(success, similarity);
}

// ============================================================
// 人脸预处理 + ONNX 推理
// ============================================================

std::vector<float> FaceAuthWorker::extractFeature(
    const cv::Mat &faceImg,
    Ort::Session &session,
    const Ort::MemoryInfo &memInfo,
    const char *inputNames[],
    const char *outputNames[],
    const std::vector<int64_t> &inputShape)
{
    const int inputH = static_cast<int>(inputShape[2]);
    const int inputW = static_cast<int>(inputShape[3]);

    // ---- 预处理：resize → BGR2RGB → 归一化 → CHW ----
    std::vector<float> inputData = preprocessFace(faceImg, inputH, inputW);
    if (inputData.empty())
        return {};

    // ========================================================
    // 创建输入张量（Ort::Value::CreateTensor）
    //
    // 使用零拷贝方式：直接引用 inputData 的内存缓冲，
    // ONNX Runtime 不会复制数据，但要求缓冲在 Run() 期间保持有效。
    //
    // 模板参数 <float> 表示数据类型为 float32（对应 ONNX_FLOAT）
    //
    // 参数：
    //   - memInfo: 内存信息（CPU）
    //   - inputData.data(): 数据指针
    //   - inputData.size(): 元素总数（非字节数）
    //   - inputShape.data(): 形状数组指针
    //   - inputShape.size(): 形状维度数
    // ========================================================
    Ort::Value inputTensor = Ort::Value::CreateTensor<float>(
        memInfo,
        inputData.data(),
        inputData.size(),
        inputShape.data(),
        inputShape.size());

    // ========================================================
    // 执行模型推理（Ort::Session::Run）
    //
    // 参数：
    //   - run_options: 推理选项（nullptr 表示默认）
    //   - input_names: 输入名称 C 字符串数组
    //   - input_values: 输入张量数组
    //   - input_count: 输入数量
    //   - output_names: 输出名称 C 字符串数组
    //   - output_count: 期望的输出数量
    //
    // 返回值：std::vector<Ort::Value>，与 output_names 一一对应
    // 推理失败时抛出 Ort::Exception
    // ========================================================
    std::vector<Ort::Value> outputs = session.Run(
        Ort::RunOptions{nullptr},
        inputNames, &inputTensor, 1,
        outputNames, 1);

    if (outputs.empty())
        return {};

    // ========================================================
    // 读取输出张量数据
    //
    // outputs[0] 是第一个输出张量（FaceNet 为 512 维特征向量）
    //
    // GetTensorMutableData<float>() 返回指向张量内部缓冲的 float 指针，
    // 无需额外拷贝即可读取。
    //
    // GetTensorTypeAndShapeInfo().GetElementCount() 返回元素总数，
    // 用于确定特征维度（通常为 512）。
    // ========================================================
    float *outputData = outputs[0].GetTensorMutableData<float>();

    auto outputInfo = outputs[0].GetTensorTypeAndShapeInfo();
    size_t outputCount = outputInfo.GetElementCount();

    // 将输出拷贝到独立 vector（输出张量析构后仍可安全使用）
    std::vector<float> feature(outputData, outputData + outputCount);

    return feature;
}

// ============================================================
// 人脸预处理
// ============================================================

std::vector<float> FaceAuthWorker::preprocessFace(const cv::Mat &faceImg,
                                                   int inputH, int inputW)
{
    if (faceImg.empty())
        return {};

    // 1. Resize 到模型输入尺寸
    cv::Mat resized;
    cv::resize(faceImg, resized, cv::Size(inputW, inputH));

    // 2. BGR → RGB（FaceNet 模型期望 RGB 通道顺序）
    cv::Mat rgb;
    cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);

    // 3. 转为 float32 并归一化到 [-1, 1]
    //    公式: normalized = (pixel / 127.5) - 1.0
    //    这是 FaceNet 最常用的归一化方式
    cv::Mat floatImg;
    rgb.convertTo(floatImg, CV_32FC3);
    floatImg = (floatImg - 127.5) / 127.5;

    // 4. HWC → CHW（通道分离并连续排列）
    //    ONNX 模型输入格式为 NCHW: [batch, channel, height, width]
    //    而 OpenCV Mat 默认为 HWC 布局，需要转置
    std::vector<cv::Mat> channels(3);
    cv::split(floatImg, channels);  // channels[0]=R, [1]=G, [2]=B

    // 5. 将三个通道的数据连续拷贝到一维数组（CHW 布局）
    const size_t channelSize = static_cast<size_t>(inputH) * inputW;
    std::vector<float> inputData(3 * channelSize);

    for (int c = 0; c < 3; ++c) {
        // 使用 memcpy 批量拷贝，比逐像素访问高效
        std::memcpy(inputData.data() + c * channelSize,
                    channels[c].data,
                    channelSize * sizeof(float));
    }

    return inputData;
}

// ============================================================
// 余弦相似度计算
// ============================================================

float FaceAuthWorker::cosineSimilarity(const std::vector<float> &a,
                                       const std::vector<float> &b)
{
    if (a.empty() || b.empty() || a.size() != b.size())
        return 0.0f;

    // 计算点积和各自 L2 范数
    float dot = 0.0f;
    float normA = 0.0f;
    float normB = 0.0f;

    for (size_t i = 0; i < a.size(); ++i) {
        dot += a[i] * b[i];
        normA += a[i] * a[i];
        normB += b[i] * b[i];
    }

    normA = std::sqrt(normA);
    normB = std::sqrt(normB);

    if (normA < 1e-8f || normB < 1e-8f)
        return 0.0f;

    return dot / (normA * normB);
}
