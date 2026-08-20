#include "riskmodel.h"

#include <cmath>
#include <algorithm>

namespace {

// 将数值裁剪到 [0,1]
double clip01(double v)
{
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
}

// 均值
double mean(const QVector<qreal> &v)
{
    if (v.isEmpty()) return 0.0;
    double sum = 0.0;
    for (qreal x : v) sum += x;
    return sum / v.size();
}

// 标准差
double stddev(const QVector<qreal> &v)
{
    if (v.size() < 2) return 0.0;
    const double m = mean(v);
    double acc = 0.0;
    for (qreal x : v) {
        const double d = x - m;
        acc += d * d;
    }
    return std::sqrt(acc / v.size());
}

// 人类相似度：拖拽时长（秒）
// 0.6~3.5s 最像人；过快(<0.15s)或过慢(>8s)疑似脚本。
double durationScore(double sec)
{
    if (sec < 0.15) return 0.0;
    if (sec < 0.6)  return 0.5 + 0.5 * (sec - 0.15) / 0.45;
    if (sec <= 3.5) return 1.0;
    if (sec <= 8.0) return 1.0 - 0.7 * (sec - 3.5) / 4.5;
    return 0.3;
}

} // namespace

RiskAssessment RiskAssessmentModel::assess(const QVector<TrajectoryPoint> &trajectory)
{
    RiskAssessment r;

    const int n = trajectory.size();

    // 采样点过少 → 无法做行为分析，判为程序化拖拽
    if (n < 4) {
        r.isHuman = false;
        r.humanScore = 0.0f;
        r.reason = QStringLiteral("轨迹采样点过少，疑似程序化拖拽");
        return r;
    }

    const qint64 durationMs = trajectory.last().tMs - trajectory.first().tMs;
    const qreal  distance   = trajectory.last().x - trajectory.first().x;

    if (durationMs <= 0) {
        r.isHuman = false;
        r.humanScore = 0.0f;
        r.reason = QStringLiteral("拖拽时长异常");
        return r;
    }

    // ---------- 1. 特征提取 ----------
    QVector<qreal> speeds;         // 分段速度 (px/ms)
    QVector<qreal> accels;         // 分段加速度
    qint64 pauseMs = 0;            // 停顿累计
    int reversals = 0;             // 方向回退次数

    int prevSign = 0;
    for (int i = 1; i < n; ++i) {
        const qint64 dt = trajectory[i].tMs - trajectory[i - 1].tMs;
        const qreal  dx = trajectory[i].x - trajectory[i - 1].x;
        if (dt <= 0)
            continue;

        const qreal v = dx / dt;
        speeds.append(v);

        // 停顿：位移≈0 且时间间隔较长
        if (std::fabs(dx) < 0.5 && dt > 80)
            pauseMs += dt;

        // 回退：位移方向变号
        if (dx > 0.5) {
            if (prevSign < 0) ++reversals;
            prevSign = 1;
        } else if (dx < -0.5) {
            if (prevSign > 0) ++reversals;
            prevSign = -1;
        }
    }

    for (int i = 1; i < speeds.size(); ++i) {
        accels.append(speeds[i] - speeds[i - 1]);
    }

    const double avgSpeed  = distance / static_cast<double>(durationMs);  // px/ms
    const double speedStd  = stddev(speeds);
    const double accelStd  = stddev(accels);
    const double pauseRatio = static_cast<double>(pauseMs) / durationMs;

    // 速度变异系数 CV = std/mean（衡量“是否匀速”；脚本 CV≈0）
    const double cv = (avgSpeed > 1e-9) ? speedStd / avgSpeed : 0.0;

    // ---------- 2. 人类相似度（每个特征 0~1） ----------
    const double sDur = durationScore(durationMs / 1000.0);       // 时长
    const double sCv  = clip01(cv / 0.9);                         // 非匀速程度
    const double sJit = clip01(accelStd / 0.15);                  // 加速度抖动
    const double sRev = reversals <= 0 ? 0.6
                      : reversals <= 4 ? 1.0
                      : reversals <= 8 ? 0.7 : 0.3;               // 少量回退
    const double sPau = clip01(pauseRatio / 0.20);                // 停顿占比

    // ---------- 3. 逻辑回归式打分 ----------
    // z = w·x + b，权重为经验值（可依据标注样本重新拟合）
    const double z = 0.7 * sDur + 0.9 * sCv + 0.6 * sJit
                   + 0.4 * sRev + 0.3 * sPau - 1.35;
    const double score = 1.0 / (1.0 + std::exp(-z));

    r.humanScore = static_cast<float>(clip01(score));
    r.isHuman = r.humanScore >= 0.5f;

    // 判定说明
    if (r.isHuman) {
        r.reason = QStringLiteral("行为特征正常，判定为真人（置信度 %1%）")
                       .arg(QString::number(r.humanScore * 100.0f, 'f', 0));
    } else if (sCv < 0.15 && durationMs < 400) {
        r.reason = QStringLiteral("拖拽速度过于均匀且过快，疑似脚本操作");
    } else if (sDur < 0.2) {
        r.reason = QStringLiteral("拖拽时长过短，疑似程序化操作");
    } else if (sJit < 0.1 && sCv < 0.2) {
        r.reason = QStringLiteral("轨迹过于平滑，缺少自然人抖动");
    } else {
        r.reason = QStringLiteral("行为特征异常，疑似非真人操作");
    }

    return r;
}
