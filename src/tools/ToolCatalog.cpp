#include "ToolCatalog.h"
namespace solero {
const QList<ToolPreset>& ToolCatalog::presets() {
    static const QList<ToolPreset> p = [] {
        QList<ToolPreset> v;
        auto nexus = [](QString id, QString name, QString author, QString modId,
                        QString exe, QString args, QStringList needs = {}) {
            ToolPreset t; t.id=id; t.name=name; t.author=author; t.source=ToolSource::Nexus;
            t.nexusModId=modId; t.creditUrl="https://www.nexusmods.com/skyrimspecialedition/mods/"+modId;
            t.exeRelPath=exe; t.args=args; t.proton=true; t.needs=needs; return t;
        };
        auto github = [](QString id, QString name, QString author, QString owner, QString repo,
                         QString assetMatch, QString exe, QString args) {
            ToolPreset t; t.id=id; t.name=name; t.author=author; t.source=ToolSource::Github;
            t.githubOwner=owner; t.githubRepo=repo; t.assetMatch=assetMatch;
            t.creditUrl="https://github.com/"+owner+"/"+repo;
            t.authorUrl="https://github.com/"+owner;
            t.exeRelPath=exe; t.args=args; t.proton=true; return t;
        };

        {
            ToolPreset t = nexus("xedit", "SSEEdit (xEdit)", "ElminsterAU & the xEdit Team", "164",
                                 "SSEEdit.exe", "-sse");
            t.description = "Edit, clean, conflict-check and patch Skyrim plugins (.esp/.esm).";
            t.docsUrl = "https://tes5edit.github.io/docs/";
            t.authorUrl = "https://www.nexusmods.com/users/167469";
            t.extraActions = {
                { "Quick Auto Clean", "SSEEditQuickAutoClean.exe", "-sse", "" },
                { "Quick Show Conflicts", "SSEEdit.exe", "-sse -quickshowconflicts", "" },
            };
            v << t;
        }

        {
            ToolPreset t = nexus("dyndolod", "DynDOLOD", "Sheson", "68518",
                                 "DynDOLODx64.exe", "-sse");
            t.description = "Generate distant LOD for objects, trees and terrain - crisp far views.";
            t.docsUrl = "https://dyndolod.info/";
            t.authorUrl = "https://www.nexusmods.com/users/3155782";
            t.producesOutput = true;
            t.outputModName = "DynDOLOD Output";
            t.writesOutputDirectly = true;
            t.clearsOutputBeforeRun = true;
            v << t;
        }

        {
            ToolPreset t = nexus("anvillod", "AnvilLOD", "CageTV / Julio005", "194477",
                                 "AnvilLOD.App.exe", "");
            t.description = "Generate object and tree LOD from Solero's deployed Data folder. Run TexGen first. Uses its own output mod; switching from DynDOLOD requires the author's save migration steps.";
            t.docsUrl = "https://github.com/CageTV/AnvilLOD#readme";
            t.authorUrl = "https://github.com/CageTV";
            t.producesOutput = true;
            t.outputModName = "AnvilLOD Output";
            t.writesOutputDirectly = true;
            t.clearsOutputBeforeRun = true;
            // The framework-dependent WPF app targets .NET 10. The SDK setup
            // installs the current LTS including its Windows Desktop runtime.
            t.needsDotNet = true;
            v << t;
        }

        {
            ToolPreset t = github("xlodgen", "xLODGen", "Sheson & the xEdit Team", "sheson", "xLODGen",
                                  "xLODGen.", "xLODGenx64.exe", "-sse");
            t.docsUrl = "https://dyndolod.info/Help/xLODGen";
            t.description = "Generate terrain LOD meshes and textures using the author's official xLODGen beta release.";
            t.producesOutput = true;
            t.outputModName = "xLODGen Output";
            t.writesOutputDirectly = true;
            v << t;
        }

        {
            ToolPreset t = nexus("texgen", "TexGen", "Sheson", "68518",
                                 "TexGenx64.exe", "-sse");
            t.description = "Generate object LOD textures and tree billboards for DynDOLOD.";
            t.docsUrl = "https://dyndolod.info/Help/TexGen";
            t.authorUrl = "https://www.nexusmods.com/users/3155782";
            t.producesOutput = true;
            t.outputModName = "TexGen Output";
            t.writesOutputDirectly = true;
            v << t;
        }

        {
            ToolPreset t = nexus("nemesis", "Nemesis", "ShikyoKira", "60033",
                                 "Nemesis Unlimited Behavior Engine.exe", "");
            t.description = "Animation behavior engine - patches behaviors so animation mods work together.";
            t.docsUrl = "https://github.com/ShikyoKira/Project-New-Reign---Nemesis-Main";
            t.authorUrl = "https://www.nexusmods.com/users/16675984";
            t.producesOutput = true;
            t.outputModName = "Nemesis Output";
            t.runsFromDataDir = true; // ERROR(1008) unless it runs from inside Data
            v << t;
        }

        {
            // 5.8.x is 64-bit only and ships plain BodySlide.exe; the "BodySlide
            // x64.exe" name belongs to older releases.
            ToolPreset t = nexus("bodyslide", "BodySlide and Outfit Studio",
                                 "Ousnius & Caliente", "201",
                                 "CalienteTools/BodySlide/BodySlide.exe", "");
            t.description = "Build body meshes and outfits to your chosen shape and presets.";
            t.docsUrl = "https://github.com/ousnius/BodySlide-and-Outfit-Studio";
            t.authorUrl = "https://www.nexusmods.com/users/4448560";
            t.producesOutput = true;
            t.outputModName = "BodySlide Output";
            // BodySlide reads the SliderSets/ShapeData that body mods (CBBE, HIMBO)
            // install into Data/CalienteTools/BodySlide, and writes the meshes it
            // builds back into Data. Mirroring it into Data puts it alongside that
            // mod data, which is exactly the layout it expects.
            t.runsFromDataDir = true;
            // Outfit Studio ships alongside it and needs the same Data placement.
            t.extraActions = {{ "Open Outfit Studio",
                                "CalienteTools/BodySlide/OutfitStudio.exe", "",
                                "BodySlide Output" }};
            v << t;
        }

        {
            ToolPreset t = github("pandora", "Pandora Behaviour Engine", "Monitor221hb",
                                   "Monitor221hz", "Pandora-Behaviour-Engine-Plus",
                                   "Pandora_Behaviour_Engine", "Pandora Behaviour Engine+.exe", "");
            t.description = "Fast multi-threaded animation behaviour engine (Nemesis alternative).";
            t.docsUrl = "https://github.com/Monitor221hz/Pandora-Behaviour-Engine-Plus";
            t.authorUrl = "https://github.com/Monitor221hz";
            t.proton = true;
            t.producesOutput = true;
            t.outputModName = "Pandora Output";
            t.writesOutputDirectly = true;
            t.clearsOutputBeforeRun = true;
            v << t;
        }

        {
            ToolPreset t = nexus("eslifier", "ESLifier", "MaskPlague", "145168",
                                 "ESLifier.exe", "");
            t.description = "Compact and ESL-flag plugins to save load-order slots.";
            t.docsUrl = "https://github.com/MaskPlague/ESLifier";
            t.authorUrl = "https://www.nexusmods.com/users/34479385";
            t.producesOutput = true;
            t.outputModName = "ESLifier Output";
            v << t;
        }

        {
            ToolPreset t = github("pgpatcher", "PGPatcher", "hakasapl", "hakasapl", "PGPatcher",
                                  "PGPatcher-", "PGPatcher.exe", "--ignore-mo2vfscheck");
            t.description = "Auto-patch meshes for parallax / complex-material PBR shaders.";
            t.docsUrl = "https://github.com/hakasapl/PGPatcher";
            t.proton = true;
            t.producesOutput = true;
            t.outputModName = "PGPatcher Output";
            t.writesOutputDirectly = true;
            // Reads source meshes from the fake-MO2 mod list: previous PGPatcher
            // and generated LOD assets must all be absent from its inputs.
            t.clearsOutputBeforeRun = true;
            t.additionalOutputsToDisable = {"DynDOLOD", "TexGen"};
            v << t;
        }

        {
            ToolPreset t = github("synthesis", "Synthesis", "Mutagen-Modding", "Mutagen-Modding",
                                  "Synthesis", "Synthesis", "Synthesis.exe", "");
            t.description = "Run automated, modular load-order patchers (Mutagen-based).";
            t.docsUrl = "https://github.com/Mutagen-Modding/Synthesis";
            t.proton = true;  // ship the Windows build (Synthesis.exe via Proton)
            t.needsDotNet = true; // framework-dependent .NET app - needs the .NET Desktop Runtime in the prefix
            t.producesOutput = true;
            t.outputModName = "Synthesis Output";
            v << t;
        }

        {
            ToolPreset t = github("radium", "Radium Textures", "SulfurNitride",
                                  "SulfurNitride", "Radium-Textures", "radium-textures-linux",
                                  "radium-textures", "");
            t.description = "Optimize and compress textures to cut VRAM use (VRAMr alternative).";
            t.docsUrl = "https://github.com/SulfurNitride/Radium-Textures";
            t.proton = false;
            t.producesOutput = true;
            t.outputModName = "Radium Output";
            t.writesOutputDirectly = true;
            v << t;
        }

        {
            ToolPreset t = nexus("acmos", "ACMOS Road Generator", "DoubleYou", "79205",
                                 "ACMOS Road Generator.exe", "");
            t.description = "Add roads or paths to xLODGen terrain LOD for A Clear Map of Skyrim. Run after generating terrain LOD; use Paths Only with FOLIP.";
            t.docsUrl = "https://www.nexusmods.com/skyrimspecialedition/mods/79205";
            t.authorUrl = "https://github.com/DoubleYouC";
            t.producesOutput = true;
            t.outputModName = "ACMOS Road Generator Output";
            t.writesOutputDirectly = true;
            t.iconResource = ":/icons/tools/acmos.ico";
            v << t;
        }

        {
            ToolPreset t = nexus("easynpc-next", "EasyNPC Next", "AlaxoucheModding / focustense", "187138",
                                 "EasyNPC.exe", "");
            t.description = "Choose NPC appearances and merge their face data with gameplay changes. Select the output mod's Data folder in EasyNPC before building.";
            t.docsUrl = "https://www.nexusmods.com/skyrimspecialedition/mods/187138";
            t.authorUrl = "https://github.com/Alaxouche/EasyNPC-Next";
            t.iconResource = ":/icons/tools/easynpc-next.ico";
            t.needsDotNet = true;
            t.producesOutput = true;
            t.outputModName = "EasyNPC Next Output";
            t.writesOutputDirectly = true;
            v << t;
        }

        {
            // The former Nexus page (188398) is removed. The author's
            // official GitHub releases still publish the Windows build.
            ToolPreset t = github("autoblend", "AutoBlend", "Cl3mus", "Cl3mus33", "AutoBlend",
                                  "win-x64.zip", "AutoBlend.exe", "");
            t.description = "Patch landscape meshes to alpha-blend where texture variants support it.";
            t.docsUrl = "https://github.com/Cl3mus33/AutoBlend";
            t.producesOutput = true;
            t.outputModName = "AutoBlend Output";
            t.writesOutputDirectly = true;
            t.clearsOutputBeforeRun = true;
            v << t;
        }

        {
            ToolPreset t = nexus("landscapefixer", "Landscape Fixer", "Cl3mus", "198142",
                                 "LandscapeFixer.exe", "");
            t.description = "Fix landscape snow and blending in one run and one output plugin. Replaces separate Snow Fixer and AutoBlend runs; run before PGPatcher and LOD generation.";
            t.docsUrl = "https://github.com/Cl3mus33/LandscapeFixer";
            t.authorUrl = "https://github.com/Cl3mus33";
            t.producesOutput = true;
            t.outputModName = "Landscape Fixer Output";
            t.writesOutputDirectly = true;
            t.clearsOutputBeforeRun = true;
            t.additionalOutputsToDisable = {"AutoBlend", "Snow Fixer"};
            t.iconResource = ":/icons/tools/landscapefixer.ico";
            v << t;
        }

        for (auto& t : v)
            if (t.iconResource.isEmpty()) t.iconResource = ":/icons/tools/" + t.id + ".png";
        return v;
    }();
    return p;
}
const ToolPreset* ToolCatalog::byId(const QString& id) {
    for (const auto& t : presets()) if (t.id == id) return &t;
    return nullptr;
}
QString ToolCatalog::dyndolodResourcesModId() { return "52897"; }
}
