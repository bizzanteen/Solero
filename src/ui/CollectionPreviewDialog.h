#pragma once

#include <QString>

class QWidget;

namespace solero {

QString openCollection(const QString& profilesRoot, QWidget* parent, const QString& link);

} // namespace solero
