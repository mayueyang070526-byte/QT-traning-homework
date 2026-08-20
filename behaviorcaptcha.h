#ifndef BEHAVIORCAPTCHA_H
#define BEHAVIORCAPTCHA_H

#include <QDialog>
#include <QImage>
#include <QVector>
#include <QColor>
#include <QString>

#include "riskmodel.h"

/**
 * @brief 行为式滑块验证码（AI 风控辅助验证）
 *
 * 替代传统字符验证码：用户拖动滑块将「拼图块」对齐到背景缺口，
 * 系统在释放滑块时做双重校验：
 *   1. 位置校验：拼图块是否与缺口对齐（误差 ≤ 4px）；
 *   2. AI 行为风控：调用 RiskAssessmentModel 分析拖拽轨迹，
 *      判断操作者是真人还是程序化脚本。
 *
 * 校验通过后自动 accept()；位置不对或行为异常时给出提示并允许重试。
 */
class BehaviorCaptcha : public QDialog
{
    Q_OBJECT

public:
    explicit BehaviorCaptcha(QWidget *parent = nullptr);

    /// 是否通过验证（拼图对齐 + AI 判定真人）
    bool passed() const { return m_passed; }

    /// AI 风险评估的真人概率（0~1，仅通过后有意义）
    float humanScore() const { return m_humanScore; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    /// 生成拼图背景（渐变 + 随机几何图形纹理）
    void generateBackground();

    /// 根据鼠标 x 更新滑块位置
    void setSliderFromMouse(int mouseX);

    /// 重置滑块与轨迹（重试时调用，并随机化缺口位置）
    void resetSlider();

    /// 释放滑块后的双重校验
    void finishVerification();

    // ---- 几何参数 ----
    int m_puzzleLeft, m_puzzleTop, m_puzzleW, m_puzzleH;
    int m_trackLeft, m_trackTop, m_trackW, m_trackH;
    int m_handleW;
    int m_pieceW, m_pieceH;
    int m_pieceY;          ///< 拼图块/缺口的垂直坐标（居中）
    int m_maxSlide;        ///< 滑块最大可滑动距离

    // ---- 状态 ----
    QImage m_bg;           ///< 程序生成的拼图背景
    int m_targetX = 0;     ///< 缺口目标 x（相对拼图区）
    int m_pieceX = 0;      ///< 当前拼图块 x（相对拼图区）
    int m_sliderPos = 0;   ///< 滑块位置（0 ~ m_maxSlide）
    bool m_dragging = false;
    qint64 m_pressMs = 0;  ///< 按下时刻（用于计算轨迹时间）
    QVector<TrajectoryPoint> m_traj;  ///< 拖拽轨迹

    QString m_status;
    QColor m_statusColor;
    bool m_passed = false;
    float m_humanScore = 0.0f;

    static constexpr int kTolerance = 4;  ///< 位置对齐容差（像素）
};

#endif // BEHAVIORCAPTCHA_H
