#pragma once

#include <QStylePlugin>

class BQSStylePlugin final : public QStylePlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QStyleFactoryInterface" FILE "bqsstyle.json")

public:
    QStyle *create(const QString &key) override;
};
