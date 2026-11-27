#pragma once
#include "FomodEngine.h"
#include <QJsonArray>
#include <QJsonObject>

namespace solero {

// The non-widget counterpart of FomodWizard. Uses the same parser, dependency
// evaluator and file collector; selection IDs remain stable across hidden steps.
class FomodSession {
public:
    FomodEngine engine;
    FomodEngine::Selection selection;
    void initialize(const FomodEngine::Selection& seed = {});
    bool choose(const QJsonArray& changes, QString* error);
    QStringList errors() const;
    QJsonObject describe() const;
    QJsonArray choiceLog() const;
private:
    void normalize();
    bool m_stable = true;
};
}
