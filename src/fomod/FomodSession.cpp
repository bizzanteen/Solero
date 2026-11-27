#include "FomodSession.h"
#include <QJsonDocument>

namespace solero {
namespace {
QString typeName(OptionType t) {
    switch(t) {
    case OptionType::Required: return "Required";
    case OptionType::Recommended: return "Recommended";
    case OptionType::NotUsable: return "NotUsable";
    case OptionType::CouldBeUsable: return "CouldBeUsable";
    default: return "Optional";
    }
}
QString groupName(GroupType t) {
    switch(t) {
    case GroupType::ExactlyOne:return "SelectExactlyOne";
    case GroupType::AtMostOne:return "SelectAtMostOne";
    case GroupType::AtLeastOne:return "SelectAtLeastOne";
    case GroupType::All:return "SelectAll";
    default:return "SelectAny";
    }
}
QJsonArray filesJson(const QList<FomodFile>& files) {
    QJsonArray out;
    for(const auto& f:files)out.append(QJsonObject{{"source",f.source},{"destination",f.destination},
        {"folder",f.isFolder},{"priority",f.priority}});
    return out;
}
}

void FomodSession::initialize(const FomodEngine::Selection& seed) { selection=seed; normalize(); }

void FomodSession::normalize() {
    const auto& module=engine.module();
    m_stable=false;
    for(int pass=0;pass<32;++pass) {
        const auto before=selection;
        for(int si=0;si<module.steps.size();++si) {
            const bool visible=engine.isStepVisible(si,selection);
            for(int gi=0;gi<module.steps[si].groups.size();++gi) {
                const auto& g=module.steps[si].groups[gi];
                const bool exclusive=g.type==GroupType::ExactlyOne || g.type==GroupType::AtMostOne;
                QString picked,firstUsable;
                // Required options take precedence over recommendations in radio groups.
                if(visible && exclusive)for(int oi=0;oi<g.options.size();++oi) {
                    if(engine.effectiveType(g.options[oi],selection)==OptionType::Required) {
                        picked=FomodEngine::selKey(si,gi,oi);break;
                    }
                }
                for(int oi=0;oi<g.options.size();++oi) {
                    const QString key=FomodEngine::selKey(si,gi,oi);
                    if(!visible){selection.remove(key);continue;}
                    const auto type=engine.effectiveType(g.options[oi],selection);
                    if(firstUsable.isEmpty() && type!=OptionType::NotUsable)firstUsable=key;
                    bool on=selection.value(key,false);
                    if(!selection.contains(key) && type==OptionType::Recommended)on=true;
                    if(type==OptionType::Required || g.type==GroupType::All)on=true;
                    if(type==OptionType::NotUsable)on=false;
                    if(exclusive && on) {
                        if(picked.isEmpty())picked=key;
                        on=key==picked;
                    }
                    selection.insert(key,on);
                }
                if(visible && g.type==GroupType::ExactlyOne && picked.isEmpty() && !firstUsable.isEmpty())
                    selection[firstUsable]=true;
            }
        }
        if(selection==before){m_stable=true;break;}
    }
}

bool FomodSession::choose(const QJsonArray& changes,QString* error) {
    const auto original=selection;
    const auto& steps=engine.module().steps;
    for(const auto& value:changes) {
        const auto change=value.toObject();const QString key=change["id"].toString();
        const auto parts=key.split('/');bool ok=false;
        const int si=parts.value(0).toInt(&ok);
        bool valid=ok && parts.size()==3 && si>=0 && si<steps.size();
        const int gi=parts.value(1).toInt(&ok);valid=valid && ok && gi>=0 && gi<steps.value(si).groups.size();
        const int oi=parts.value(2).toInt(&ok);valid=valid && ok && oi>=0 && oi<steps.value(si).groups.value(gi).options.size();
        if(!valid || key!=FomodEngine::selKey(si,gi,oi) || !change["selected"].isBool()) {
            selection=original;*error="Each choice needs a valid option id and boolean selected value";return false;
        }
        if(!engine.isStepVisible(si,selection)) {
            selection=original;*error="Option belongs to a hidden step: "+key;return false;
        }
        const auto& group=steps[si].groups[gi];const bool selected=change["selected"].toBool();
        const auto type=engine.effectiveType(group.options[oi],selection);
        if((selected && type==OptionType::NotUsable) || (!selected && (type==OptionType::Required || group.type==GroupType::All))) {
            selection=original;*error="Option is required or unavailable: "+key;return false;
        }
        if(selected && (group.type==GroupType::ExactlyOne || group.type==GroupType::AtMostOne))
            for(int i=0;i<group.options.size();++i)selection[FomodEngine::selKey(si,gi,i)]=false;
        selection[key]=selected;
    }
    normalize();
    if(!m_stable){selection=original;normalize();*error="Installer visibility/flag conditions do not converge";return false;}
    return true;
}

QStringList FomodSession::errors() const {
    QStringList out;
    if(!m_stable)out<<"Installer visibility/flag conditions do not converge";
    const auto& steps=engine.module().steps;
    for(int si=0;si<steps.size();++si) {
        if(!engine.isStepVisible(si,selection))continue;
        for(int gi=0;gi<steps[si].groups.size();++gi) {
            const auto& group=steps[si].groups[gi];int count=0;
            for(int oi=0;oi<group.options.size();++oi) {
                const bool on=selection.value(FomodEngine::selKey(si,gi,oi));
                const auto type=engine.effectiveType(group.options[oi],selection);
                count+=on;
                if((type==OptionType::Required && !on) || (type==OptionType::NotUsable && on))
                    out<<"Invalid required/unavailable option: "+group.options[oi].name;
            }
            if((group.type==GroupType::ExactlyOne && count!=1) ||
               (group.type==GroupType::AtMostOne && count>1) ||
               (group.type==GroupType::AtLeastOne && count<1) ||
               (group.type==GroupType::All && count!=group.options.size()))
                out<<steps[si].name+" / "+group.name+": "+groupName(group.type)+" constraint not satisfied";
        }
    }
    return out;
}

QJsonArray FomodSession::choiceLog() const {
    QJsonArray out;const auto& steps=engine.module().steps;
    for(int si=0;si<steps.size();++si) {
        if(!engine.isStepVisible(si,selection))continue;
        QJsonArray names,ids;
        for(int gi=0;gi<steps[si].groups.size();++gi)
            for(int oi=0;oi<steps[si].groups[gi].options.size();++oi)
                if(selection.value(FomodEngine::selKey(si,gi,oi))) {
                    names.append(steps[si].groups[gi].options[oi].name);ids.append(FomodEngine::selKey(si,gi,oi));
                }
        out.append(QJsonObject{{"step",steps[si].name},{"stepIndex",si},{"selected",names},{"optionIds",ids}});
    }
    return out;
}

QJsonObject FomodSession::describe() const {
    QJsonArray steps;const auto& module=engine.module();
    for(int si=0;si<module.steps.size();++si) {
        QJsonArray groups;
        for(int gi=0;gi<module.steps[si].groups.size();++gi) {
            const auto& group=module.steps[si].groups[gi];QJsonArray options;
            for(int oi=0;oi<group.options.size();++oi) {
                const auto& opt=group.options[oi];const QString id=FomodEngine::selKey(si,gi,oi);
                options.append(QJsonObject{{"id",id},{"name",opt.name},{"description",opt.description},
                    {"image",opt.imagePath},{"type",typeName(engine.effectiveType(opt,selection))},
                    {"selected",selection.value(id,false)},{"files",filesJson(opt.files)}});
            }
            groups.append(QJsonObject{{"name",group.name},{"type",groupName(group.type)},{"options",options}});
        }
        steps.append(QJsonObject{{"index",si},{"name",module.steps[si].name},
            {"visible",engine.isStepVisible(si,selection)},{"groups",groups}});
    }
    QJsonObject flags;
    const auto currentFlags=engine.flagsFor(selection);
    for(auto it=currentFlags.cbegin();it!=currentFlags.cend();++it)flags[it.key()]=it.value();
    return {{"moduleName",module.moduleName},{"steps",steps},
        {"files",filesJson(engine.collectFiles(selection))},{"errors",QJsonArray::fromStringList(errors())},
        {"flags",flags}};
}
}
