#include "behaviorcaptcha.h"

#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QDateTime>
#include <QRandomGenerator>
#include <QTimer>
#include <QFont>

// ============================================================
// 构造
// ============================================================

BehaviorCaptcha::BehaviorCaptcha(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("行为验证"));
    setFixedSize(400, 320);
    setModal(true);

    // 几何布局（与 paintEvent 保持一致）
    m_puzzleLeft = 20;
    m_puzzleTop  = 48;
    m_puzzleW    = 360;
    m_puzzleH    = 160;

    m_trackLeft = 20;
    m_trackTop  = 224;
    m_trackW    = 360;
    m_trackH    = 48;

    m_handleW = 52;
    m_pieceW  = 52;
    m_pieceH  = 52;
    m_pieceY  = (m_puzzleH - m_pieceH) / 2;          // 垂直居中
    m_maxSlide = m_trackW - m_handleW;

    m_statusColor = QColor("#8a90bd");
    m_status = QStringLiteral("按住滑块，向右拖动完成拼图");

    generateBackground();
    resetSlider();
}

// ============================================================
// 背景生成（程序化，无需外部图片资源）
// ============================================================

void BehaviorCaptcha::generateBackground()
{
    m_bg = QImage(m_puzzleW, m_puzzleH, QImage::Format_RGB888);

    QPainter p(&m_bg);
    p.setRenderHint(QPainter::Antialiasing);

    // 渐变底色
    QLinearGradient grad(0, 0, m_puzzleW, m_puzzleH);
    grad.setColorAt(0.0, QColor("#3a5bc7"));
    grad.setColorAt(1.0, QColor("#9b6bff"));
    p.fillRect(m_bg.rect(), grad);

    // 随机几何图形纹理（增强拼图块的可辨识度）
    auto *rng = QRandomGenerator::global();
    const QColor light(255, 255, 255, 60);
    const QColor dark(0, 0, 0, 40);

    for (int i = 0; i < 14; ++i) {
        const int x = rng->bounded(m_puzzleW);
        const int y = rng->bounded(m_puzzleH);
        const int r = 6 + rng->bounded(26);
        p.setBrush((i % 2 == 0) ? light : dark);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(x, y), r, r);
    }

    for (int i = 0; i < 6; ++i) {
        const int x1 = rng->bounded(m_puzzleW);
        const int y1 = rng->bounded(m_puzzleH);
        const int x2 = rng->bounded(m_puzzleW);
        const int y2 = rng->bounded(m_puzzleH);
        p.setPen(QPen(light, 2 + rng->bounded(3)));
        p.drawLine(x1, y1, x2, y2);
    }

    // 轻微噪点，增加纹理细节
    for (int i = 0; i < 1200; ++i) {
        const int x = rng->bounded(m_puzzleW);
        const int y = rng->bounded(m_puzzleH);
        const int c = 120 + rng->bounded(100);
        m_bg.setPixel(x, y, qRgb(c, c, c));
    }
}

// ============================================================
// 重置
// ============================================================

void BehaviorCaptcha::resetSlider()
{
    m_sliderPos = 0;
    m_pieceX = 0;
    m_dragging = false;
    m_traj.clear();
    m_targetX = QRandomGenerator::global()->bounded(m_puzzleW - m_pieceW + 1);
}

// ============================================================
// 鼠标交互
// ============================================================

void BehaviorCaptcha::setSliderFromMouse(int mouseX)
{
    const int raw = mouseX - m_trackLeft - m_handleW / 2;
    m_sliderPos = qBound(0, raw, m_maxSlide);
    m_pieceX = m_sliderPos;
}

void BehaviorCaptcha::mousePressEvent(QMouseEvent *event)
{
    const QRect track(m_trackLeft, m_trackTop, m_trackW, m_trackH);
    if (event->button() == Qt::LeftButton && track.contains(event->pos())) {
        m_dragging = true;
        m_pressMs = QDateTime::currentMSecsSinceEpoch();
        setSliderFromMouse(event->pos().x());
        m_traj.clear();
        m_traj.append({0, static_cast<qreal>(m_sliderPos)});
        update();
    }
}

void BehaviorCaptcha::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragging)
        return;
    setSliderFromMouse(event->pos().x());
    const qint64 t = QDateTime::currentMSecsSinceEpoch() - m_pressMs;
    m_traj.append({t, static_cast<qreal>(m_sliderPos)});
    update();
}

void BehaviorCaptcha::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_dragging || event->button() != Qt::LeftButton)
        return;
    m_dragging = false;
    const qint64 t = QDateTime::currentMSecsSinceEpoch() - m_pressMs;
    m_traj.append({t, static_cast<qreal>(m_sliderPos)});
    finishVerification();
    update();
}

// ============================================================
// 双重校验
// ============================================================

void BehaviorCaptcha::finishVerification()
{
    // 1. 位置校验
    const int error = qAbs(m_pieceX - m_targetX);
    if (error > kTolerance) {
        m_status = QStringLiteral("未对齐缺口，请重试");
        m_statusColor = QColor("#ff5f6d");
        resetSlider();
        return;
    }

    // 2. AI 行为风控
    const RiskAssessment ra = RiskAssessmentModel::assess(m_traj);
    m_humanScore = ra.humanScore;

    if (ra.isHuman) {
        m_passed = true;
        m_status = QStringLiteral("验证通过 · ") + ra.reason;
        m_statusColor = QColor("#27c08a");
        QTimer::singleShot(500, this, &QDialog::accept);
    } else {
        m_status = ra.reason + QStringLiteral("，请重试");
        m_statusColor = QColor("#ff5f6d");
        resetSlider();
    }
}

// ============================================================
// 绘制
// ============================================================

void BehaviorCaptcha::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    // 深色背景
    p.fillRect(rect(), QColor("#14162b"));

    // 标题
    p.setPen(QColor("#eaeaf5"));
    QFont titleFont = font();
    titleFont.setPointSize(12);
    titleFont.setBold(true);
    p.setFont(titleFont);
    p.drawText(QRect(0, 10, width(), 28), Qt::AlignCenter,
               QStringLiteral("行为验证 · 拖动滑块完成拼图"));

    // ---- 拼图区 ----
    const QRect puzzle(m_puzzleLeft, m_puzzleTop, m_puzzleW, m_puzzleH);
    p.drawImage(puzzle, m_bg);

    // 缺口（目标位置）
    const QRectF gap(m_targetX + m_puzzleLeft, m_pieceY + m_puzzleTop,
                     m_pieceW, m_pieceH);
    p.setPen(QPen(QColor(255, 255, 255, 200), 2, Qt::DashLine));
    p.setBrush(QColor(0, 0, 0, 70));
    p.drawRoundedRect(gap, 5, 5);

    // 拼图块（跟随滑块，内容取自缺口处背景）
    const QImage pieceImg = m_bg.copy(m_targetX, m_pieceY, m_pieceW, m_pieceH);
    const QRectF pieceRect(m_pieceX + m_puzzleLeft, m_pieceY + m_puzzleTop,
                           m_pieceW, m_pieceH);
    p.drawImage(pieceRect.topLeft(), pieceImg);
    p.setPen(QPen(QColor(255, 255, 255, 235), 2));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(pieceRect, 5, 5);

    // ---- 滑块轨道 ----
    const QRect track(m_trackLeft, m_trackTop, m_trackW, m_trackH);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#2a2d52"));
    p.drawRoundedRect(track, 8, 8);

    // 轨道内提示文字
    p.setPen(QColor("#8a90bd"));
    QFont hintFont = font();
    hintFont.setPointSize(10);
    p.setFont(hintFont);
    p.drawText(track, Qt::AlignCenter, QStringLiteral("按住滑块，向右拖动"));

    // 滑块手柄
    const QRectF handle(m_trackLeft + m_sliderPos, m_trackTop, m_handleW, m_trackH);
    p.setBrush(m_dragging ? QColor("#3a5bc7") : QColor("#4e73df"));
    p.drawRoundedRect(handle, 8, 8);

    // 手柄上的箭头
    const qreal cx = handle.center().x();
    const qreal cy = handle.center().y();
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    QPolygonF tri;
    tri << QPointF(cx - 4, cy - 8) << QPointF(cx - 4, cy + 8) << QPointF(cx + 7, cy);
    p.drawPolygon(tri);

    // ---- 状态文字 ----
    p.setPen(m_statusColor);
    QFont statusFont = font();
    statusFont.setPointSize(10);
    statusFont.setBold(true);
    p.setFont(statusFont);
    p.drawText(QRect(0, 288, width(), 22), Qt::AlignCenter, m_status);
}
