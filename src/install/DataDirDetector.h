#pragma once
#include "InstallLayout.h"
#include <QStringList>

namespace solero {

class DataDirDetector {
public:
    // paths: archive-relative, '/'-separated, no leading slash.
    static InstallLayout detect(const QStringList& paths);
    // Preview the exact game-relative destination used by a simple install.
    // Empty means installer metadata or a file outside the selected root.
    static QString destinationFor(QString source, const InstallLayout& layout);
    static QStringList problems(const QStringList& destinations);
    static bool isDataMarkerDir(const QString& name);

private:
    static bool isPluginFile(const QString& name);
    static QString topComponent(const QString& path);
};

} // namespace solero
