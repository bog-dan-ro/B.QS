#include "BQSStylePlugin.hpp"

#include <bqs/style/BQSStyle.hpp>

#include <QString>

QStyle *BQSStylePlugin::create(const QString &key)
{
    if (key.compare(QStringLiteral("BQS"), Qt::CaseInsensitive) == 0
        || key.compare(QStringLiteral("BQSStyle"), Qt::CaseInsensitive) == 0) {
        return new bqs::style::BQSStyle;
    }

    return nullptr;
}
