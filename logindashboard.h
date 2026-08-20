#ifndef LOGINDASHBOARD_H
#define LOGINDASHBOARD_H

#include <QDialog>
#include <QWidget>
#include <QString>
#include <QVector>

#include <vector>
#include <utility>

#include "userdao.h"  // LoginStats / LoginLogEntry

class QLabel;
class QTableWidget;
class QPushButton;

/**
 * @brief 统计卡片（自定义绘制）
 *
 * 展示单个统计指标：大数字 + 标题 + 左侧强调色竖条。
 * 深色卡片风格，与登录系统整体视觉一致。
 */
class StatCard : public QWidget
{
public:
    /// @param title 指标标题（如 "总登录次数"）
    /// @param accent 左侧强调色（如 "#4e73df"）
    explicit StatCard(const QString &title, const QString &accent,
                      QWidget *parent = nullptr);

    /// 设置主数值文本（如 "128" 或 "87.5%"）
    void setValue(const QString &value);

    /// 设置卡片底部的辅助说明（如 "较昨日 +12"）
    void setFootnote(const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
    QString m_value;
    QString m_footnote;
    QString m_accent;
};

/**
 * @brief 环形图（登录方式分布，自定义绘制）
 *
 * 以甜甜圈图展示「密码登录」与「人脸登录」的次数占比，
 * 中心显示总次数，底部绘制图例。
 */
class DonutChart : public QWidget
{
public:
    explicit DonutChart(QWidget *parent = nullptr);

    /// @param passwordCount 密码登录次数
    /// @param faceCount 人脸登录次数
    void setData(int passwordCount, int faceCount);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_passwordCount = 0;
    int m_faceCount = 0;
};

/**
 * @brief 柱状图（近 N 日登录趋势，自定义绘制）
 */
class BarChart : public QWidget
{
public:
    explicit BarChart(QWidget *parent = nullptr);

    /// @param labels 横轴标签（日期）
    /// @param values 每个标签对应的登录次数
    void setData(const QVector<QString> &labels, const QVector<int> &values);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QVector<QString> m_labels;
    QVector<int> m_values;
};

/**
 * @brief 登录日志可视化仪表盘
 *
 * 以模态对话框展示：
 *   1. 顶部统计卡片（总次数 / 成功 / 失败 / 成功率）
 *   2. 登录方式分布环形图
 *   3. 近 7 日登录趋势柱状图
 *   4. 最近登录记录表格
 *
 * 所有图表均为 QPainter 自定义绘制，不依赖 Qt Charts 模块。
 */
class LoginDashboard : public QDialog
{
    Q_OBJECT

public:
    explicit LoginDashboard(QWidget *parent = nullptr);

    /// 填充仪表盘数据（由外部从数据库查询后传入）
    void setData(const LoginStats &stats,
                 const std::vector<std::pair<QString, int>> &trend,
                 const std::vector<LoginLogEntry> &recent);

private:
    void buildUi();

    // ---- UI 组件 ----
    StatCard *m_totalCard = nullptr;
    StatCard *m_successCard = nullptr;
    StatCard *m_failedCard = nullptr;
    StatCard *m_rateCard = nullptr;
    DonutChart *m_donut = nullptr;
    BarChart *m_bar = nullptr;
    QLabel *m_updatedLabel = nullptr;
    QTableWidget *m_table = nullptr;
    QPushButton *m_closeButton = nullptr;
};

#endif // LOGINDASHBOARD_H
