#include "logindashboard.h"

#include <QPainter>
#include <QPainterPath>
#include <QBrush>
#include <QFont>
#include <QFontMetrics>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QHeaderView>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFrame>
#include <QDateTime>
#include <QDate>
#include <QMap>

#include <algorithm>
#include <cmath>

// ============================================================
// 配色（深色安全仪表盘风格）
// ============================================================
namespace Colors {
const QColor bg("#14162b");
const QColor panel("#1f2240");
const QColor panelBorder("#2e3260");
const QColor titleText("#eaeaf5");
const QColor muted("#8a90bd");
const QColor grid("#2e3260");
const QColor blue("#4e73df");
const QColor green("#27c08a");
const QColor red("#ff5f6d");
const QColor orange("#f5a623");
const QColor purple("#9b6bff");
const QColor cyan("#2ec4b6");
}

// ============================================================
// StatCard
// ============================================================

StatCard::StatCard(const QString &title, const QString &accent, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
    , m_value(QStringLiteral("0"))
    , m_accent(accent)
{
    setMinimumSize(150, 96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void StatCard::setValue(const QString &value)
{
    if (m_value == value)
        return;
    m_value = value;
    update();
}

void StatCard::setFootnote(const QString &text)
{
    if (m_footnote == text)
        return;
    m_footnote = text;
    update();
}

void StatCard::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF r = rect().adjusted(0, 0, -1, -1);
    const qreal radius = 12.0;

    // 卡片背景
    QPainterPath bgPath;
    bgPath.addRoundedRect(r, radius, radius);
    p.fillPath(bgPath, Colors::panel);
    p.setPen(QPen(Colors::panelBorder, 1));
    p.drawPath(bgPath);

    // 左侧强调色竖条
    QPainterPath accentPath;
    QRectF accentRect(r.left(), r.top() + 18, 4, r.height() - 36);
    accentPath.addRoundedRect(accentRect, 2, 2);
    p.fillPath(accentPath, QColor(m_accent));

    const qreal padLeft = r.left() + 24;

    // 标题（顶部）
    QFont titleFont = font();
    titleFont.setPointSize(9);
    titleFont.setWeight(QFont::DemiBold);
    p.setFont(titleFont);
    p.setPen(Colors::muted);
    p.drawText(QRectF(padLeft, r.top() + 14, r.width() - padLeft - 12, 18),
               Qt::AlignLeft | Qt::AlignVCenter, m_title);

    // 主数值（居中偏下，大号）
    QFont valueFont = font();
    valueFont.setPointSize(24);
    valueFont.setWeight(QFont::Bold);
    p.setFont(valueFont);
    p.setPen(Colors::titleText);
    p.drawText(QRectF(padLeft, r.top() + 34, r.width() - padLeft - 12, 38),
               Qt::AlignLeft | Qt::AlignVCenter, m_value);

    // 底部辅助说明
    if (!m_footnote.isEmpty()) {
        QFont footFont = font();
        footFont.setPointSize(8);
        p.setFont(footFont);
        p.setPen(Colors::muted);
        p.drawText(QRectF(r.left() + 12, r.bottom() - 24, r.width() - 24, 16),
                   Qt::AlignRight | Qt::AlignVCenter, m_footnote);
    }
}

// ============================================================
// DonutChart
// ============================================================

DonutChart::DonutChart(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(260, 220);
}

void DonutChart::setData(int passwordCount, int faceCount)
{
    m_passwordCount = passwordCount;
    m_faceCount = faceCount;
    update();
}

void DonutChart::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const int total = m_passwordCount + m_faceCount;
    const int thickness = 28;

    // 环形区域（居中，留出图例空间）
    const int side = qMin(width(), height() - 44);
    const QRectF fullRect((width() - side) / 2.0, 8, side, side);
    const QRectF ring = fullRect.adjusted(thickness, thickness,
                                          -thickness, -thickness);

    QFont legendFont = font();
    legendFont.setPointSize(9);

    if (total <= 0) {
        // 无数据：灰色空环
        QPen emptyPen(Colors::panelBorder, thickness);
        emptyPen.setCapStyle(Qt::FlatCap);
        p.setPen(emptyPen);
        p.drawArc(ring, 0, 360 * 16);

        p.setFont(QFont(font().family(), 12));
        p.setPen(Colors::muted);
        p.drawText(fullRect, Qt::AlignCenter, QStringLiteral("暂无数据"));
        return;
    }

    // 分段绘制（从顶部开始，顺时针）
    const auto drawSegment = [&](int value, const QColor &color, int &start) {
        if (value <= 0)
            return;
        const int span = static_cast<int>(-std::round(value * 360.0 / total * 16.0));
        QPen pen(color, thickness);
        pen.setCapStyle(Qt::FlatCap);
        p.setPen(pen);
        p.drawArc(ring, start, span);
        start += span;
    };

    int start = 90 * 16;  // 从 12 点方向开始
    drawSegment(m_passwordCount, Colors::blue, start);
    drawSegment(m_faceCount, Colors::green, start);

    // 中心文本：总次数 + 标签
    p.setPen(Colors::titleText);
    QFont numFont = font();
    numFont.setPointSize(22);
    numFont.setWeight(QFont::Bold);
    p.setFont(numFont);
    p.drawText(fullRect.adjusted(0, -8, 0, -8), Qt::AlignCenter, QString::number(total));

    p.setFont(legendFont);
    p.setPen(Colors::muted);
    p.drawText(fullRect.adjusted(0, 22, 0, 22), Qt::AlignCenter, QStringLiteral("总登录"));

    // 底部图例
    const int legendY = height() - 34;
    const int legendTotalWidth = 320;
    const int legendX0 = (width() - legendTotalWidth) / 2;

    auto drawLegendEntry = [&](int x, const QColor &color, const QString &text) {
        p.setBrush(color);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(x, legendY, 12, 12), 3, 3);
        p.setPen(Colors::titleText);
        p.drawText(QRectF(x + 18, legendY - 4, 120, 20),
                   Qt::AlignLeft | Qt::AlignVCenter, text);
    };

    drawLegendEntry(legendX0, Colors::blue,
                    QStringLiteral("密码登录 %1").arg(m_passwordCount));
    drawLegendEntry(legendX0 + 150, Colors::green,
                    QStringLiteral("人脸登录 %1").arg(m_faceCount));
}

// ============================================================
// BarChart
// ============================================================

BarChart::BarChart(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(260, 220);
}

void BarChart::setData(const QVector<QString> &labels, const QVector<int> &values)
{
    m_labels = labels;
    m_values = values;
    update();
}

void BarChart::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF r = rect().adjusted(20, 16, -20, -8);

    if (m_labels.isEmpty()) {
        p.setPen(Colors::muted);
        p.drawText(r, Qt::AlignCenter, QStringLiteral("暂无数据"));
        return;
    }

    const int maxValue = std::max(1, *std::max_element(m_values.begin(), m_values.end()));
    const qreal plotHeight = r.height() - 40;   // 顶部留数值，底部留标签
    const qreal barBottom = r.top() + 22 + plotHeight;
    const int n = m_labels.size();
    const qreal slotWidth = r.width() / n;
    const qreal barWidth = qMin<qreal>(slotWidth * 0.55, 46.0);

    // 水平网格线
    p.setPen(QPen(Colors::grid, 1, Qt::DashLine));
    for (int i = 0; i <= 3; ++i) {
        const qreal y = barBottom - plotHeight * i / 3.0;
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }

    QFont labelFont = font();
    labelFont.setPointSize(8);

    for (int i = 0; i < n; ++i) {
        const qreal cx = r.left() + slotWidth * i + slotWidth / 2.0;
        const int value = m_values.value(i, 0);
        const qreal barH = (maxValue > 0) ? plotHeight * value / maxValue : 0;

        // 柱体
        QRectF barRect(cx - barWidth / 2.0, barBottom - barH, barWidth, barH);
        if (barH > 0) {
            QColor color = Colors::blue;
            QLinearGradient grad(barRect.topLeft(), barRect.bottomLeft());
            grad.setColorAt(0, color.lighter(115));
            grad.setColorAt(1, color.darker(110));
            p.setBrush(grad);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(barRect, 4, 4);
        }

        // 数值（柱顶上方）
        if (value > 0) {
            p.setPen(Colors::titleText);
            QFont vFont = font();
            vFont.setPointSize(8);
            vFont.setWeight(QFont::DemiBold);
            p.setFont(vFont);
            p.drawText(QRectF(cx - 30, barRect.top() - 20, 60, 16),
                       Qt::AlignCenter, QString::number(value));
        }

        // 横轴标签（MM-dd）
        p.setFont(labelFont);
        p.setPen(Colors::muted);
        const QString shortLabel = m_labels.value(i).mid(5);  // 去掉 "yyyy-"
        p.drawText(QRectF(cx - slotWidth / 2.0, r.bottom() - 24, slotWidth, 20),
                   Qt::AlignCenter, shortLabel);
    }
}

// ============================================================
// LoginDashboard
// ============================================================

LoginDashboard::LoginDashboard(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("登录日志可视化仪表盘"));
    resize(860, 720);
    buildUi();
}

void LoginDashboard::buildUi()
{
    // 整体深色背景
    setStyleSheet(QStringLiteral(
        "QDialog { background-color: %1; }").arg(Colors::bg.name()));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 20);
    root->setSpacing(16);

    // ---- 标题栏 ----
    auto *headerLayout = new QHBoxLayout;
    auto *titleLabel = new QLabel(QStringLiteral("登录日志可视化仪表盘"), this);
    titleLabel->setStyleSheet(QStringLiteral(
        "color: #eaeaf5; font-size: 20px; font-weight: bold;"));
    headerLayout->addWidget(titleLabel);

    m_updatedLabel = new QLabel(this);
    m_updatedLabel->setStyleSheet(QStringLiteral(
        "color: #8a90bd; font-size: 12px;"));
    headerLayout->addWidget(m_updatedLabel);
    headerLayout->addStretch();

    m_closeButton = new QPushButton(QStringLiteral("关闭"), this);
    m_closeButton->setCursor(Qt::PointingHandCursor);
    m_closeButton->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: #2e3260; color: #eaeaf5;"
        "  border: none; border-radius: 8px; padding: 8px 22px; font-size: 13px; }"
        "QPushButton:hover { background-color: #3a3f76; }"));
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::accept);
    headerLayout->addWidget(m_closeButton);
    root->addLayout(headerLayout);

    // ---- 统计卡片行 ----
    auto *cardsLayout = new QHBoxLayout;
    cardsLayout->setSpacing(16);
    m_totalCard = new StatCard(QStringLiteral("总登录次数"), Colors::blue.name(), this);
    m_successCard = new StatCard(QStringLiteral("成功登录"), Colors::green.name(), this);
    m_failedCard = new StatCard(QStringLiteral("失败登录"), Colors::red.name(), this);
    m_rateCard = new StatCard(QStringLiteral("成功率"), Colors::orange.name(), this);
    cardsLayout->addWidget(m_totalCard);
    cardsLayout->addWidget(m_successCard);
    cardsLayout->addWidget(m_failedCard);
    cardsLayout->addWidget(m_rateCard);
    root->addLayout(cardsLayout);

    // ---- 图表行 ----
    auto *chartsLayout = new QHBoxLayout;
    chartsLayout->setSpacing(16);

    // 左：登录方式分布
    auto *donutPanel = new QFrame(this);
    donutPanel->setStyleSheet(QStringLiteral(
        "QFrame { background-color: #1f2240; border: 1px solid #2e3260;"
        "  border-radius: 12px; }"));
    auto *donutPanelLayout = new QVBoxLayout(donutPanel);
    donutPanelLayout->setContentsMargins(12, 12, 12, 12);
    auto *donutTitle = new QLabel(QStringLiteral("登录方式分布"), donutPanel);
    donutTitle->setStyleSheet(QStringLiteral(
        "color: #eaeaf5; font-size: 14px; font-weight: bold; border: none;"));
    donutPanelLayout->addWidget(donutTitle);
    m_donut = new DonutChart(donutPanel);
    donutPanelLayout->addWidget(m_donut, 1);
    chartsLayout->addWidget(donutPanel, 1);

    // 右：近 7 日趋势
    auto *barPanel = new QFrame(this);
    barPanel->setStyleSheet(QStringLiteral(
        "QFrame { background-color: #1f2240; border: 1px solid #2e3260;"
        "  border-radius: 12px; }"));
    auto *barPanelLayout = new QVBoxLayout(barPanel);
    barPanelLayout->setContentsMargins(12, 12, 12, 12);
    auto *barTitle = new QLabel(QStringLiteral("近 7 日登录趋势"), barPanel);
    barTitle->setStyleSheet(QStringLiteral(
        "color: #eaeaf5; font-size: 14px; font-weight: bold; border: none;"));
    barPanelLayout->addWidget(barTitle);
    m_bar = new BarChart(barPanel);
    barPanelLayout->addWidget(m_bar, 1);
    chartsLayout->addWidget(barPanel, 1);

    root->addLayout(chartsLayout, 1);

    // ---- 最近记录 ----
    auto *recentTitle = new QLabel(QStringLiteral("最近登录记录"), this);
    recentTitle->setStyleSheet(QStringLiteral(
        "color: #eaeaf5; font-size: 14px; font-weight: bold;"));
    root->addWidget(recentTitle);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels(
        {QStringLiteral("时间"), QStringLiteral("用户名"),
         QStringLiteral("登录方式"), QStringLiteral("结果"), QStringLiteral("相似度")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setFocusPolicy(Qt::NoFocus);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setAlternatingRowColors(false);
    m_table->setStyleSheet(QStringLiteral(
        "QTableWidget { background-color: #1f2240; color: #eaeaf5;"
        "  border: 1px solid #2e3260; border-radius: 12px;"
        "  gridline-color: #2e3260; font-size: 12px; }"
        "QHeaderView::section { background-color: #2a2d52; color: #b8bde0;"
        "  border: none; padding: 8px; font-weight: bold; }"
        "QTableWidget::item { padding: 6px; }"));
    m_table->verticalHeader()->setDefaultSectionSize(32);
    root->addWidget(m_table, 1);
}

void LoginDashboard::setData(const LoginStats &stats,
                             const std::vector<std::pair<QString, int>> &trend,
                             const std::vector<LoginLogEntry> &recent)
{
    // ---- 更新时间 ----
    m_updatedLabel->setText(
        QStringLiteral("数据更新于 %1")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));

    // ---- 统计卡片 ----
    m_totalCard->setValue(QString::number(stats.total));
    m_successCard->setValue(QString::number(stats.successCount));
    m_failedCard->setValue(QString::number(stats.failedCount));
    m_rateCard->setValue(QStringLiteral("%1%").arg(
        QString::number(stats.successRate() * 100.0, 'f', 1)));
    m_rateCard->setFootnote(QStringLiteral("成功率"));

    // ---- 登录方式分布 ----
    m_donut->setData(stats.passwordCount, stats.faceCount);

    // ---- 近 7 日趋势（补齐缺失日期为 0） ----
    QVector<QString> labels;
    QVector<int> values;
    QMap<QString, int> countMap;
    for (const auto &entry : trend)
        countMap.insert(entry.first, entry.second);

    const QDate today = QDate::currentDate();
    for (int i = 6; i >= 0; --i) {
        const QDate d = today.addDays(-i);
        const QString key = d.toString(QStringLiteral("yyyy-MM-dd"));
        labels.append(key);
        values.append(countMap.value(key, 0));
    }
    m_bar->setData(labels, values);

    // ---- 最近记录表格 ----
    m_table->setRowCount(static_cast<int>(recent.size()));
    for (int row = 0; row < static_cast<int>(recent.size()); ++row) {
        const LoginLogEntry &e = recent[row];

        auto makeItem = [this](const QString &text) {
            auto *item = new QTableWidgetItem(text);
            item->setTextAlignment(Qt::AlignCenter);
            return item;
        };

        m_table->setItem(row, 0, makeItem(e.timestamp));
        m_table->setItem(row, 1, makeItem(e.username));

        const bool isFace = (e.method == QStringLiteral("face"));
        m_table->setItem(row, 2, makeItem(isFace ? QStringLiteral("人脸识别")
                                                 : QStringLiteral("账号密码")));

        // 结果列着色
        auto *resultItem = makeItem(e.success ? QStringLiteral("成功")
                                              : QStringLiteral("失败"));
        resultItem->setForeground(e.success ? Colors::green : Colors::red);
        m_table->setItem(row, 3, resultItem);

        // 相似度列
        QString simText;
        if (e.success && !isFace)
            simText = QStringLiteral("—");
        else
            simText = QString::number(static_cast<double>(e.similarity), 'f', 2);
        m_table->setItem(row, 4, makeItem(simText));

        // 交替行背景
        if (row % 2 == 1) {
            const QColor alt("#262a4d");
            for (int col = 0; col < 5; ++col)
                if (m_table->item(row, col))
                    m_table->item(row, col)->setBackground(alt);
        }
    }
}
