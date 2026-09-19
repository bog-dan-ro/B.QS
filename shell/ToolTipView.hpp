#pragma once

#include "shell/ShellWidget.hpp"

#include <QIcon>

namespace bqs::shell {

class ToolTipView final : public ShellWidget
{
    Q_OBJECT

public:
    explicit ToolTipView(QWidget *parent = nullptr);

    void setContent(const QIcon &icon, const QString &title, const QString &subTitle);
    QSize preferredSize() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QIcon m_icon;
    QString m_title;
    QString m_subTitle;
};

} // namespace bqs::shell
