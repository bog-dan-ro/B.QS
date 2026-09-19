#pragma once

#include <QIcon>
#include <QStringView>

namespace bqs::shell {

void configureApplicationIconTheme();
QIcon applicationIcon(QStringView iconName);

} // namespace bqs::shell
