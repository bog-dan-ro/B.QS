#pragma once

#include <QAbstractButton>

class QPaintEvent;
class QPainter;

namespace bqs::shell {

/*!
 * A button painted with the Deskbar's own visual language.
 *
 * The host QStyle is deliberately bypassed: B.QS may run inside a desktop
 * whose push buttons look nothing like Haiku's logo strip and application
 * rows.
 */
class DeskbarButton : public QAbstractButton
{
    Q_OBJECT

public:
    enum class Role
    {
        Header,
        Application
    };

    explicit DeskbarButton(Role role, QWidget *parent = nullptr);

    Role role() const;
    void setDisclosureVisible(bool visible);
    bool isDisclosureVisible() const;
    void setGroupCount(int count);
    int groupCount() const;

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void paintHeader(QPainter *painter);
    void paintApplication(QPainter *painter);

    Role m_role;
    bool m_disclosureVisible = false;
    int m_groupCount = 1;
};

} // namespace bqs::shell
