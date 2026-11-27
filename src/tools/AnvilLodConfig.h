#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QString>

namespace solero::AnvilLodConfig {
struct Paths {
    QString instance, game, mods, profiles, overwrite, data, plugins, output;
};
// Configure the generated MO2-compatible instance without resetting quality,
// worldspace, grass, tree or other user-selected generation settings.
inline QJsonObject withPaths(QJsonObject settings, const Paths& paths) {
    settings["UseMo2"] = true;
    settings["UseVortex"] = false;
    settings["Mo2Instance"] = paths.instance;
    settings["Mo2Profile"] = "solero";
    settings["Mo2GamePath"] = paths.game;
    settings["Mo2ModsFolder"] = paths.mods;
    settings["Mo2ProfilesFolder"] = paths.profiles;
    settings["Mo2OverwriteFolder"] = paths.overwrite;
    settings["DataFolder"] = paths.data;
    settings["PluginsTxt"] = paths.plugins;
    settings["OutputFolder"] = paths.output;
    auto presets = settings["Presets"].toArray();
    for (int i = 0; i < presets.size(); ++i) {
        auto preset = presets[i].toObject();
        if (!preset["Values"].isObject()) continue;
        auto values = preset["Values"].toObject();
        values["OutputFolder"] = paths.output;
        preset["Values"] = values;
        presets[i] = preset;
    }
    if (!presets.isEmpty()) settings["Presets"] = presets;
    return settings;
}
}
