#ifndef RISKMODEL_H
#define RISKMODEL_H

#include <QVector>
#include <QString>

/// 拖拽轨迹采样点（相对拖拽起点）
struct TrajectoryPoint
{
    qint64 tMs;   ///< 相对起点的时间（毫秒）
    qreal  x;     ///< 滑块横向位置（像素）
};

/// 行为风险评估结果
struct RiskAssessment
{
    bool isHuman = false;      ///< 是否判定为真人
    float humanScore = 0.0f;   ///< 真人概率 0.0 ~ 1.0
    QString reason;            ///< 判定说明（供界面展示）
};

/**
 * @brief 轻量级行为风控模型（AI 风险评估）
 *
 * 通过分析滑块拖拽轨迹的「时空特征」判断操作者是真人还是程序化脚本：
 *
 *   1. 特征工程（Feature Engineering）：
 *      - 拖拽总时长 duration
 *      - 平均速度 / 速度变异系数（CV，衡量是否匀速）
 *      - 加速度抖动 jitter（高频微小波动）
 *      - 方向回退次数 reversals（犹豫、修正）
 *      - 停顿占比 pauseRatio
 *   2. 逻辑回归式打分（Logistic-style scoring）：
 *      对每个特征计算「人类相似度」(0~1)，加权线性组合后经 sigmoid
 *      函数映射为 [0,1] 的真人概率，阈值 0.5 判定真人。
 *
 * 判据依据：真人拖拽通常具备适中时长、非匀速变速、微小抖动与少量停顿；
 * 脚本/机器拖拽通常表现为瞬时完成、速度恒定、无抖动、无停顿。
 *
 * 说明：本模型为「特征工程 + 逻辑回归」的轻量级分类器，无需额外网络权重，
 * 满足“集成轻量级 AI 推理能力”的要求；权重可按实际样本进一步拟合调整。
 */
class RiskAssessmentModel
{
public:
    /// 评估一条拖拽轨迹是否来自真人
    static RiskAssessment assess(const QVector<TrajectoryPoint> &trajectory);
};

#endif // RISKMODEL_H
