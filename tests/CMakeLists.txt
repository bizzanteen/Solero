function(add_solero_test name)
  add_executable(${name} ${name}.cpp
    ../src/core/ModList.cpp
    ../src/core/PluginList.cpp
    ../src/core/LoadOrderBackup.cpp
    ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
    ../src/core/ProfileManager.cpp
    ../src/core/AppConfig.cpp
    ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
    ../src/ai/AITransaction.cpp
  )
  target_include_directories(${name} PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_executable(test_CollectionPlan test_CollectionPlan.cpp ../src/collections/CollectionPlan.cpp)
target_include_directories(test_CollectionPlan PRIVATE ../src)
target_link_libraries(test_CollectionPlan PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_CollectionPlan COMMAND test_CollectionPlan)

add_solero_test(test_CollectionFiles)
target_sources(test_CollectionFiles PRIVATE test_CollectionFiles.h)
target_sources(test_CollectionFiles PRIVATE
  ../src/collections/CollectionFiles.cpp ../src/collections/CollectionPlan.cpp
  ../src/collections/CollectionProfile.cpp ../src/loot/LootUserlist.cpp
  ../src/fomod/FomodSession.cpp ../src/fomod/FomodEngine.cpp ../src/fomod/FomodCondition.cpp
  ../src/install/ModInstaller.cpp ../src/install/DataDirDetector.cpp ../src/install/ArchiveTool.cpp
  ../src/install/PluginScanner.cpp
  ../src/bethini/IniFile.cpp
)
target_link_libraries(test_CollectionFiles PRIVATE Qt6::Xml)
if(BZip2_FOUND)
  target_compile_definitions(test_CollectionFiles PRIVATE SOLERO_HAVE_BZIP2)
  target_link_libraries(test_CollectionFiles PRIVATE BZip2::BZip2)
endif()

add_solero_test(test_ModList)
add_solero_test(test_ModVariants)
add_solero_test(test_InstallConflict)
add_solero_test(test_InstallGrouping)

add_executable(test_GroupExistingMods test_GroupExistingMods.cpp
  ../src/install/GroupExistingMods.cpp
  ../src/core/ModList.cpp
  ../src/core/Log.cpp)
target_include_directories(test_GroupExistingMods PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_GroupExistingMods PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_GroupExistingMods COMMAND test_GroupExistingMods)

# nexusSuccessorFileId is header-only (nexus/FileSuccessor.h) but pulls in NexusApi.
add_executable(test_FileSuccessor test_FileSuccessor.cpp)
target_include_directories(test_FileSuccessor PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_FileSuccessor PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_FileSuccessor COMMAND test_FileSuccessor)
add_solero_test(test_AppConfig)
add_solero_test(test_VersionUtil)
add_solero_test(test_PluginList)
add_solero_test(test_Profile)

add_executable(test_ToolsManagerDialog test_ToolsManagerDialog.cpp
  ../src/ui/ToolsManagerDialog.cpp ../src/tools/ToolCatalog.cpp)
target_include_directories(test_ToolsManagerDialog PRIVATE ../src)
target_link_libraries(test_ToolsManagerDialog PRIVATE Qt6::Core Qt6::Widgets Qt6::Test)
add_test(NAME test_ToolsManagerDialog COMMAND test_ToolsManagerDialog)
add_solero_test(test_DeploySignature)
add_solero_test(test_LoadOrderBackup)

# LootUserlist is pure line-based YAML editing - no libloot, no Qt Widgets.
add_executable(test_LootUserlist test_LootUserlist.cpp ../src/loot/LootUserlist.cpp)
target_include_directories(test_LootUserlist PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_LootUserlist PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_LootUserlist COMMAND test_LootUserlist)

add_executable(test_MirrorPick test_MirrorPick.cpp ../src/nexus/MirrorPick.cpp)
target_include_directories(test_MirrorPick PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_MirrorPick PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_MirrorPick COMMAND test_MirrorPick)

# resolveToolExe is header-only (tools/ExeResolve.h), so no extra sources to compile.
add_executable(test_ExeResolve test_ExeResolve.cpp)
target_include_directories(test_ExeResolve PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ExeResolve PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ExeResolve COMMAND test_ExeResolve)

# SteamGameLaunch.h is header-only.
add_executable(test_SteamGameLaunch test_SteamGameLaunch.cpp)
target_include_directories(test_SteamGameLaunch PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_SteamGameLaunch PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_SteamGameLaunch COMMAND test_SteamGameLaunch)

# Source lint: fail if a UTF-8 multi-byte sequence is written as \xNN byte escapes
# inside a QStringLiteral / u"..." (renders as mojibake - see the script header).
add_test(NAME check_no_mojibake
  COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/check-no-mojibake.sh ${CMAKE_SOURCE_DIR}/src)

# UnmanagedScanner (core): pure; links DeployRecord + UnmanagedScanner only.
add_executable(test_UnmanagedScanner test_UnmanagedScanner.cpp
  ../src/deploy/UnmanagedScanner.cpp ../src/deploy/DeployRecord.cpp
  ../src/deploy/DeployJournal.cpp)
target_include_directories(test_UnmanagedScanner PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_UnmanagedScanner PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_UnmanagedScanner COMMAND test_UnmanagedScanner)

# Redactor is a small pure function (report/Redactor.cpp), no other deps.
add_executable(test_Redactor test_Redactor.cpp ../src/report/Redactor.cpp)
target_include_directories(test_Redactor PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_Redactor PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_Redactor COMMAND test_Redactor)

# ReportSubmitter::buildPayload is pure/network-free; the TU still links AppConfig +
# Log + Redactor and (for QNetworkAccessManager in submit()) Qt6::Network.
add_executable(test_ReportPayload test_ReportPayload.cpp
  ../src/report/ReportSubmitter.cpp
  ../src/report/Redactor.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp)
target_include_directories(test_ReportPayload PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ReportPayload PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME test_ReportPayload COMMAND test_ReportPayload)

# sortGate is header-only (ui/SortGate.h), so no extra sources to compile.
add_executable(test_SortGate test_SortGate.cpp)
target_include_directories(test_SortGate PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_SortGate PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_SortGate COMMAND test_SortGate)

# menuFilterMatch is header-only (ui/MenuFilter.h), so no extra sources to compile.
add_executable(test_MenuFilter test_MenuFilter.cpp)
target_include_directories(test_MenuFilter PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_MenuFilter PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_MenuFilter COMMAND test_MenuFilter)

# sanitizeArchiveEntryPath is header-only (install/ArchivePath.h).
add_executable(test_ArchivePath test_ArchivePath.cpp)
target_include_directories(test_ArchivePath PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ArchivePath PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ArchivePath COMMAND test_ArchivePath)

# ArchiveTool shells out to 7z/unrar; the tests build their own zip fixtures and
# skip when 7z is unavailable.
add_executable(test_ArchiveTool test_ArchiveTool.cpp
  ../src/install/ArchiveTool.cpp
  ../src/core/Log.cpp)
target_include_directories(test_ArchiveTool PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ArchiveTool PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ArchiveTool COMMAND test_ArchiveTool)

# The one-time staging repair reuses ArchiveTool's path expansion.
add_executable(test_StagingPathRepair test_StagingPathRepair.cpp
  ../src/install/StagingPathRepair.cpp
  ../src/install/ArchiveTool.cpp
  ../src/core/Log.cpp)
target_include_directories(test_StagingPathRepair PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_StagingPathRepair PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_StagingPathRepair COMMAND test_StagingPathRepair)

# dirHasFiles is header-only (core/FileUtil.h), so no extra sources to compile.
add_executable(test_DirHasFiles test_DirHasFiles.cpp)
target_include_directories(test_DirHasFiles PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_DirHasFiles PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_DirHasFiles COMMAND test_DirHasFiles)

# PrefixCertFix does cert/registry serialization; it links AppConfig for Proton
# detection and Log, but the tests exercise the pure parts and a temp prefix.
add_executable(test_PrefixCertFix test_PrefixCertFix.cpp
  ../src/tools/PrefixCertFix.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp)
target_include_directories(test_PrefixCertFix PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_PrefixCertFix PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_PrefixCertFix COMMAND test_PrefixCertFix)

# .NET SDK version helpers are header-only (tools/DotNetSdk.h).
add_executable(test_DotNetSdk test_DotNetSdk.cpp)
target_include_directories(test_DotNetSdk PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_DotNetSdk PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_DotNetSdk COMMAND test_DotNetSdk)

# contentLengthFromHeaders is header-only (tools/ContentLength.h).
add_executable(test_ContentLength test_ContentLength.cpp)
target_include_directories(test_ContentLength PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ContentLength PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ContentLength COMMAND test_ContentLength)

# curlStderrHint is header-only (tools/CurlError.h), so no extra sources to compile.
add_executable(test_CurlError test_CurlError.cpp)
target_include_directories(test_CurlError PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_CurlError PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_CurlError COMMAND test_CurlError)

# relativeDownloadTime is header-only (core/RelativeTime.h), so no extra sources.
add_executable(test_RelativeTime test_RelativeTime.cpp)
target_include_directories(test_RelativeTime PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_RelativeTime PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_RelativeTime COMMAND test_RelativeTime)

# HealthCheck aggregates Profile + ConflictIndex data, so link the core profile
# set plus ConflictIndex and HealthCheck itself.
add_executable(test_HealthCheck test_HealthCheck.cpp
  ../src/core/HealthCheck.cpp
  ../src/deploy/ConflictIndex.cpp
  ../src/core/ModList.cpp
  ../src/core/PluginList.cpp
  ../src/core/LoadOrderBackup.cpp
  ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
  ../src/core/ProfileManager.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/ai/AITransaction.cpp
)
target_include_directories(test_HealthCheck PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_HealthCheck PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_HealthCheck COMMAND test_HealthCheck)

function(add_solero_deploy_test name)
  add_executable(${name} ${name}.cpp
    ../src/deploy/Linker.cpp
    ../src/deploy/DeployRecord.cpp
    ../src/deploy/DeployJournal.cpp
    ../src/deploy/ConflictIndex.cpp
    ../src/deploy/DeployEngine.cpp
    ../src/deploy/ProfileArtifacts.cpp
    ../src/deploy/UnmanagedScanner.cpp
    ../src/bethini/IniFile.cpp
    ../src/loot/LootSorter.cpp
    ../src/install/PluginScanner.cpp
    ../src/core/ModList.cpp
    ../src/core/PluginList.cpp
    ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
    ../src/core/ProfileManager.cpp
    ../src/ai/AITransaction.cpp
    ../src/core/AppConfig.cpp
    ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  )
  target_include_directories(${name} PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test libloot::libloot)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_solero_deploy_test(test_Linker)
add_solero_deploy_test(test_DeployRecord)
add_solero_deploy_test(test_ConflictIndex)
add_solero_deploy_test(test_DeployEngine)
add_solero_deploy_test(test_DeployIncremental)
add_solero_deploy_test(test_DeployOrphans)
add_solero_deploy_test(test_ProfileDeployFiles)

# The generated-artifact writer shared by deploy and launch. Pure file writing, so
# it needs the profile/config/ini sources but none of the deploy or LOOT machinery.
add_executable(test_ProfileArtifacts test_ProfileArtifacts.cpp
  ../src/deploy/ProfileArtifacts.cpp
  ../src/bethini/IniFile.cpp
  ../src/core/ModList.cpp
  ../src/core/PluginList.cpp
  ../src/core/Profile.cpp
  ../src/core/ShaderCache.cpp
  ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
)
target_include_directories(test_ProfileArtifacts PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ProfileArtifacts PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ProfileArtifacts COMMAND test_ProfileArtifacts)

# ToolRunner's capture helper depends on the deploy record/engine, so reuse the
# deploy source/link set plus ToolRunner.cpp itself.
add_executable(test_ToolRunner test_ToolRunner.cpp
  ../src/tools/ToolRunner.cpp
  ../src/core/HostProcess.cpp
  ../src/tools/ToolCatalog.cpp
  ../src/deploy/Linker.cpp
  ../src/deploy/DeployRecord.cpp
  ../src/deploy/DeployJournal.cpp
  ../src/deploy/ConflictIndex.cpp
  ../src/deploy/DeployEngine.cpp
  ../src/deploy/ProfileArtifacts.cpp
  ../src/deploy/UnmanagedScanner.cpp
  ../src/bethini/IniFile.cpp
  ../src/loot/LootSorter.cpp
  ../src/install/PluginScanner.cpp
  ../src/core/ModList.cpp
  ../src/core/PluginList.cpp
  ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
  ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
)
target_include_directories(test_ToolRunner PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ToolRunner PRIVATE Qt6::Core Qt6::Test libloot::libloot)
add_test(NAME test_ToolRunner COMMAND test_ToolRunner)

# RadiumPrep reads a Profile's plugin list and writes a fake-mo2 tree +
# settings.json. Compile it with the core model sources (same set the simple
# add_solero_test helper uses) so Profile/PluginList resolve.
add_executable(test_RadiumPrep test_RadiumPrep.cpp
  ../src/install/PluginScanner.cpp
  ../src/tools/RadiumPrep.cpp
  ../src/core/ModList.cpp
  ../src/core/PluginList.cpp
  ../src/core/LoadOrderBackup.cpp
  ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
  ../src/core/ProfileManager.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/ai/AITransaction.cpp
)
target_include_directories(test_RadiumPrep PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_RadiumPrep PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_RadiumPrep COMMAND test_RadiumPrep)

# PgpatcherConfig is a pure JSON builder (no model deps) - just link the .cpp.
add_executable(test_PgpatcherConfig test_PgpatcherConfig.cpp
  ../src/tools/PgpatcherConfig.cpp)
target_include_directories(test_PgpatcherConfig PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_PgpatcherConfig PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_PgpatcherConfig COMMAND test_PgpatcherConfig)

function(add_solero_install_test name)
  add_executable(${name} ${name}.cpp
    ../src/install/ArchiveTool.cpp
    ../src/install/DataDirDetector.cpp
    ../src/install/ModInstaller.cpp
    ../src/core/ModList.cpp
    ../src/core/PluginList.cpp
    ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
    ../src/core/ProfileManager.cpp
    ../src/ai/AITransaction.cpp
    ../src/core/AppConfig.cpp
    ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  )
  target_include_directories(${name} PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_solero_install_test(test_DataDirDetector)
add_solero_install_test(test_ModInstaller)

function(add_solero_fomod_test name)
  add_executable(${name} ${name}.cpp
    ../src/fomod/FomodCondition.cpp
    ../src/fomod/FomodEngine.cpp
    ../src/core/Log.cpp
  )
  target_include_directories(${name} PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Xml Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_solero_fomod_test(test_FomodCondition)
add_solero_fomod_test(test_FomodEngine)

# FomodChoiceRecall is a pure name->index mapping helper; it pulls in the FomodEngine
# (for selKey + FomodModule), so reuse the fomod test source set plus the helper .cpp.
add_executable(test_FomodChoiceRecall test_FomodChoiceRecall.cpp
  ../src/fomod/FomodChoiceRecall.cpp
  ../src/fomod/FomodCondition.cpp
  ../src/fomod/FomodEngine.cpp
  ../src/core/Log.cpp)
target_include_directories(test_FomodChoiceRecall PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_FomodChoiceRecall PRIVATE Qt6::Core Qt6::Xml Qt6::Test)
add_test(NAME test_FomodChoiceRecall COMMAND test_FomodChoiceRecall)

# FomodScanner: the test exercises only the pure classifyModule()/
# reconstructSelection(), but the translation unit also links scanProfile()'s IO
# deps (ArchiveLocator/ArchiveTool/ModInstaller/Profile), so link the same set
# PatchScanner uses plus the archive locator + scanner.
add_executable(test_FomodScanner test_FomodScanner.cpp
  ../src/fomod/FomodScanner.cpp
  ../src/fomod/FomodCondition.cpp
  ../src/fomod/FomodEngine.cpp
  ../src/install/ArchiveLocator.cpp
  ../src/install/ArchiveTool.cpp
  ../src/install/DataDirDetector.cpp
  ../src/install/ModInstaller.cpp
  ../src/install/PluginScanner.cpp
  ../src/core/ModList.cpp
  ../src/core/PluginList.cpp
  ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
  ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
)
target_include_directories(test_FomodScanner PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_FomodScanner PRIVATE Qt6::Core Qt6::Xml Qt6::Test)
add_test(NAME test_FomodScanner COMMAND test_FomodScanner)

# PatchScanner: the test exercises only the pure candidatesForModule(), but the
# translation unit also pulls in scanProfile()'s IO deps (ModInstaller/ArchiveTool/
# Profile), so link the same set the install test uses.
add_executable(test_PatchScanner test_PatchScanner.cpp
  ../src/patch/PatchScanner.cpp
  ../src/fomod/FomodScanner.cpp
  ../src/fomod/FomodCondition.cpp
  ../src/fomod/FomodEngine.cpp
  ../src/install/ArchiveTool.cpp
  ../src/install/DataDirDetector.cpp
  ../src/install/ModInstaller.cpp
  ../src/install/PluginScanner.cpp
  ../src/core/ModList.cpp
  ../src/core/PluginList.cpp
  ../src/core/Profile.cpp
    ../src/core/ShaderCache.cpp
  ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
)
target_include_directories(test_PatchScanner PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_PatchScanner PRIVATE Qt6::Core Qt6::Xml Qt6::Test)
add_test(NAME test_PatchScanner COMMAND test_PatchScanner)

function(add_solero_tools_test name)
  add_executable(${name} ${name}.cpp
    ../src/tools/ToolStore.cpp
    ../src/install/DependencyChecker.cpp
    ../src/core/AppConfig.cpp
    ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
    ../src/core/ModList.cpp ../src/core/PluginList.cpp
    ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp ../src/ai/AITransaction.cpp
  )
  target_include_directories(${name} PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_solero_tools_test(test_ToolStore)
add_solero_tools_test(test_DependencyChecker)

function(add_solero_import_test name)
  add_executable(${name} ${name}.cpp
    ../src/import/Mo2Importer.cpp
    ../src/core/ModList.cpp ../src/core/PluginList.cpp
    ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
    ../src/ai/AITransaction.cpp ../src/core/AppConfig.cpp
    ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  )
  target_include_directories(${name} PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
  target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_solero_import_test(test_Mo2Importer)

add_executable(test_ProfileManifest test_ProfileManifest.cpp
  ../src/io/ProfileManifest.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp
  ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
  ../src/core/StagingFolder.cpp ../src/core/AppConfig.cpp
  ../src/core/Log.cpp
  ../src/ai/AITransaction.cpp)
target_include_directories(test_ProfileManifest PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ProfileManifest PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ProfileManifest COMMAND test_ProfileManifest)

add_executable(test_PluginScanner test_PluginScanner.cpp
  ../src/install/PluginScanner.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp ../src/core/StagingFolder.cpp)
target_include_directories(test_PluginScanner PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_PluginScanner PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_PluginScanner COMMAND test_PluginScanner)

# PluginFlagEditor rewrites a plugin's TES4 header flags in place; the test builds
# synthetic TES4 files (with GRUP/record walks) to guard against corruption.
add_executable(test_PluginFlagEditor test_PluginFlagEditor.cpp
  ../src/install/PluginFlagEditor.cpp
  ../src/core/Log.cpp)
target_include_directories(test_PluginFlagEditor PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_PluginFlagEditor PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_PluginFlagEditor COMMAND test_PluginFlagEditor)

add_executable(test_ToolCatalog test_ToolCatalog.cpp ../src/tools/ToolCatalog.cpp)
target_include_directories(test_ToolCatalog PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ToolCatalog PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ToolCatalog COMMAND test_ToolCatalog)

# ProtonRuntime is a header-only pure classifier (off-site requirement → runtime
# name), so the test needs no extra sources.
add_executable(test_ProtonRuntime test_ProtonRuntime.cpp)
target_include_directories(test_ProtonRuntime PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ProtonRuntime PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ProtonRuntime COMMAND test_ProtonRuntime)

add_executable(test_ToolNameMap test_ToolNameMap.cpp ../src/tools/ToolNameMap.cpp)
target_include_directories(test_ToolNameMap PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ToolNameMap PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ToolNameMap COMMAND test_ToolNameMap)

# SaveFile is the READ-ONLY .ess header parser (saves/SaveFile.cpp) + Log. It
# compiles with the same optional zlib/LZ4 feature macros as the main target (set
# in the top-level CMakeLists and inherited here) so the compressed-save path is
# exercised when a decompressor is available.
add_executable(test_SaveFile test_SaveFile.cpp
  ../src/saves/SaveFile.cpp
  ../src/core/Log.cpp)
target_include_directories(test_SaveFile PRIVATE ../src ${CMAKE_BINARY_DIR}/include ${SOLERO_SAVE_INCLUDES})
target_compile_definitions(test_SaveFile PRIVATE ${SOLERO_SAVE_DEFS})
target_link_libraries(test_SaveFile PRIVATE Qt6::Core Qt6::Test ${SOLERO_SAVE_LIBS})
add_test(NAME test_SaveFile COMMAND test_SaveFile)

# PluginOrigin is a header-only reverse-index helper; no extra sources to compile.
add_executable(test_PluginOrigin test_PluginOrigin.cpp)
target_include_directories(test_PluginOrigin PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_PluginOrigin PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_PluginOrigin COMMAND test_PluginOrigin)

# Derive the Qt plugin dir (shared by headless tests below) from the actual
# Qt6::Core library location; fall back to qmake. See test_ModListModel notes.
if(NOT _qt_plugins)
  get_target_property(_qtcore_lib Qt6::Core IMPORTED_LOCATION_RELEASE)
  if(NOT _qtcore_lib)
    get_target_property(_qtcore_lib Qt6::Core IMPORTED_LOCATION)
  endif()
  get_filename_component(_qt_libdir "${_qtcore_lib}" DIRECTORY)
  set(_qt_plugins "${_qt_libdir}/../share/qt/plugins")
  if(NOT EXISTS "${_qt_plugins}/platforms")
    get_target_property(_qmake_exe Qt6::qmake IMPORTED_LOCATION)
    execute_process(COMMAND "${_qmake_exe}" -query QT_INSTALL_PLUGINS
      OUTPUT_VARIABLE _qt_plugins OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()
endif()

add_executable(test_WabbajackEngine test_WabbajackEngine.cpp
  ../src/core/HostProcess.cpp
  ../src/wabbajack/WabbajackEngine.cpp
  ../src/tools/ToolDownloader.cpp
  ../src/tools/ToolCatalog.cpp
  ../src/install/ArchiveTool.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp
  ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp)
target_include_directories(test_WabbajackEngine PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_WabbajackEngine PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME test_WabbajackEngine COMMAND test_WabbajackEngine)
# Linking Qt6::Gui (QImage in ToolDownloader) makes QtTest spin up a
# QGuiApplication, which needs a platform plugin; run headless like ModListModel.
set_tests_properties(test_WabbajackEngine PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# WabbajackDialog filter predicate (pure static helpers passesFilters/collectTags).
# The TU pulls in the full dialog + Mo2Importer + NexusApi + ToolDownloader chain,
# so link that set; run headless like the other Widgets-linked tests.
add_executable(test_WabbajackFilter test_WabbajackFilter.cpp
  ../src/ui/WabbajackDialog.cpp
  ../src/wabbajack/WabbajackEngine.cpp
  ../src/import/Mo2Importer.cpp
  ../src/nexus/NexusApi.cpp
  ../src/core/HostProcess.cpp
  ../src/nexus/MirrorPick.cpp
  ../src/tools/ToolDownloader.cpp
  ../src/tools/ToolCatalog.cpp
  ../src/install/ArchiveTool.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp
  ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp)
target_include_directories(test_WabbajackFilter PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_WabbajackFilter PRIVATE
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Test)
add_test(NAME test_WabbajackFilter COMMAND test_WabbajackFilter)
set_tests_properties(test_WabbajackFilter PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# NxmHandler: the test exercises pure parse()/isSupportedGame(), but the TU links
# NexusApi + ToolDownloader (curl/QImage), so include that set. Headless for QImage.
add_executable(test_NxmHandler test_NxmHandler.cpp
  ../src/nexus/NxmHandler.cpp
  ../src/nexus/NexusApi.cpp
  ../src/core/HostProcess.cpp
  ../src/nexus/MirrorPick.cpp
  ../src/tools/ToolDownloader.cpp
  ../src/tools/ToolCatalog.cpp
  ../src/install/ArchiveTool.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp
  ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp)
target_include_directories(test_NxmHandler PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_NxmHandler PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Test)
add_test(NAME test_NxmHandler COMMAND test_NxmHandler)
set_tests_properties(test_NxmHandler PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# NexusApi::modPageUrl is a pure URL builder, but the TU links the full NexusApi
# chain (curl/QImage via ToolDownloader). Headless for QImage like test_NxmHandler.
add_executable(test_NexusApi test_NexusApi.cpp
  ../src/nexus/NexusApi.cpp
  ../src/core/HostProcess.cpp
  ../src/nexus/MirrorPick.cpp
  ../src/tools/ToolDownloader.cpp
  ../src/tools/ToolCatalog.cpp
  ../src/install/ArchiveTool.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp
  ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp)
target_include_directories(test_NexusApi PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_NexusApi PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Test)
add_test(NAME test_NexusApi COMMAND test_NexusApi)
set_tests_properties(test_NexusApi PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

add_executable(test_IniFile test_IniFile.cpp ../src/bethini/IniFile.cpp)
target_include_directories(test_IniFile PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_IniFile PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_IniFile COMMAND test_IniFile)

add_executable(test_FileMove test_FileMove.cpp ../src/core/FileMove.cpp)
target_include_directories(test_FileMove PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_FileMove PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_FileMove COMMAND test_FileMove)

add_executable(test_StagingFolder test_StagingFolder.cpp ../src/core/StagingFolder.cpp)
target_include_directories(test_StagingFolder PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_StagingFolder PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_StagingFolder COMMAND test_StagingFolder)

add_executable(test_OutputModMigration test_OutputModMigration.cpp
  ../src/core/OutputModMigration.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp)
target_include_directories(test_OutputModMigration PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_OutputModMigration PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_OutputModMigration COMMAND test_OutputModMigration)

add_executable(test_ShaderCache test_ShaderCache.cpp
  ../src/core/ShaderCache.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp)
target_include_directories(test_ShaderCache PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ShaderCache PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_ShaderCache COMMAND test_ShaderCache)

# ModListModel pulls in Qt Widgets/Svg (IconUtil) and AppConfig for its data()
# disk scans; the drag-drop tests only exercise moveRows/dropMimeData but still
# link the full unit.
add_executable(test_ModListModel test_ModListModel.cpp
  ../src/ui/ModListModel.cpp
  ../src/deploy/ConflictIndex.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp
  ../src/core/ModList.cpp ../src/core/PluginList.cpp
  ../src/core/ShaderCache.cpp ../src/core/Profile.cpp ../src/core/ProfileManager.cpp
  ../src/ai/AITransaction.cpp)
target_include_directories(test_ModListModel PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ModListModel PRIVATE Qt6::Core Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME test_ModListModel COMMAND test_ModListModel)
# Widgets linkage means QApplication needs a platform plugin; run headless and
# point Qt at the real plugin dir. qmake's QT_INSTALL_PLUGINS can report a stale
# symlinked prefix, so derive the dir from the actual Qt6::Core library location
# (…/lib/libQt6Core.so → …/share/qt/plugins) and fall back to qmake.
get_target_property(_qtcore_lib Qt6::Core IMPORTED_LOCATION_RELEASE)
if(NOT _qtcore_lib)
  get_target_property(_qtcore_lib Qt6::Core IMPORTED_LOCATION)
endif()
get_filename_component(_qt_libdir "${_qtcore_lib}" DIRECTORY)
set(_qt_plugins "${_qt_libdir}/../share/qt/plugins")
if(NOT EXISTS "${_qt_plugins}/platforms")
  get_target_property(_qmake_exe Qt6::qmake IMPORTED_LOCATION)
  execute_process(COMMAND "${_qmake_exe}" -query QT_INSTALL_PLUGINS
    OUTPUT_VARIABLE _qt_plugins OUTPUT_STRIP_TRAILING_WHITESPACE)
endif()
set_tests_properties(test_ModListModel PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# Locks in the column-resize model (stretch the LAST column, never a middle flex).
# Self-contained: needs only Qt Widgets, reuses the headless plugin path above.
add_executable(test_ColumnResize test_ColumnResize.cpp)
target_include_directories(test_ColumnResize PRIVATE ../src)
target_link_libraries(test_ColumnResize PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
add_test(NAME test_ColumnResize COMMAND test_ColumnResize)
set_tests_properties(test_ColumnResize PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# Locks in the shared ColumnFit helpers: fill column stays Interactive (resizable),
# not Stretch, while still filling the pane. Self-contained; needs only Qt Widgets.
add_executable(test_ColumnFit test_ColumnFit.cpp)
target_include_directories(test_ColumnFit PRIVATE ../src)
target_link_libraries(test_ColumnFit PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test)
add_test(NAME test_ColumnFit COMMAND test_ColumnFit)
set_tests_properties(test_ColumnFit PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# Header sortability across restoreState. Needs only Qt Widgets.
add_executable(test_HeaderSortable test_HeaderSortable.cpp)
target_include_directories(test_HeaderSortable PRIVATE ../src)
target_link_libraries(test_HeaderSortable PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test)
add_test(NAME test_HeaderSortable COMMAND test_HeaderSortable)
set_tests_properties(test_HeaderSortable PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# ThemeAdapter::buildPalette: pure palette logic (needs QGuiApplication for QPalette).
add_executable(test_ThemeAdapter test_ThemeAdapter.cpp
  ../src/ui/ThemeAdapter.cpp
  ../src/core/HostProcess.cpp
  ../src/core/AppConfig.cpp
  ../src/core/StagingFolder.cpp
  ../src/core/Log.cpp)
target_include_directories(test_ThemeAdapter PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ThemeAdapter PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg Qt6::Test)
add_test(NAME test_ThemeAdapter COMMAND test_ThemeAdapter)
set_tests_properties(test_ThemeAdapter PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

# HostProcess: pure flatpak-spawn command rewriting (QtCore only).
add_executable(test_HostProcess test_HostProcess.cpp ../src/core/HostProcess.cpp)
target_include_directories(test_HostProcess PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_HostProcess PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_HostProcess COMMAND test_HostProcess)

# EtaEstimator/formatDuration are header-only (wabbajack/DownloadEta.h).
add_executable(test_DownloadEta test_DownloadEta.cpp)
target_include_directories(test_DownloadEta PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_DownloadEta PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_DownloadEta COMMAND test_DownloadEta)

# Sign-in URL matching + JS quoting are header-only (ui/NexusLoginFill.h); the
# secret-tool output parser comes from NexusCredentials.
add_executable(test_NexusLoginFill test_NexusLoginFill.cpp
  ../src/nexus/NexusCredentials.cpp
  ../src/core/Log.cpp)
target_include_directories(test_NexusLoginFill PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_NexusLoginFill PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_NexusLoginFill COMMAND test_NexusLoginFill)

# shouldClearOutputBeforeRun is header-only (tools/OutputModGate.h).
add_executable(test_OutputModGate test_OutputModGate.cpp ../src/tools/ToolNameMap.cpp)
target_include_directories(test_OutputModGate PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_OutputModGate PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_OutputModGate COMMAND test_OutputModGate)

# bestFileIndexForVersion is header-only (nexus/FileVersionPick.h) but pulls NexusApi.
add_executable(test_FileVersionPick test_FileVersionPick.cpp)
target_include_directories(test_FileVersionPick PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_FileVersionPick PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_FileVersionPick COMMAND test_FileVersionPick)

# Nexus download metadata recovery is header-only (nexus/DownloadMeta.h).
add_executable(test_DownloadMeta test_DownloadMeta.cpp)
target_include_directories(test_DownloadMeta PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_DownloadMeta PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_DownloadMeta COMMAND test_DownloadMeta)

# Tool release detection and transactional replacement, with local process fixtures.
add_executable(test_ToolUpdates test_ToolUpdates.cpp
  ../src/tools/ToolCatalog.cpp
  ../src/tools/ToolDownloader.cpp ../src/install/ArchiveTool.cpp ../src/core/Log.cpp ../src/core/HostProcess.cpp)
target_include_directories(test_ToolUpdates PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ToolUpdates PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
add_test(NAME test_ToolUpdates COMMAND test_ToolUpdates)

add_executable(test_ToolUpdatesDialog test_ToolUpdatesDialog.cpp
  ../src/ui/ToolUpdatesDialog.cpp ../src/tools/ToolDownloader.cpp
  ../src/tools/ToolCatalog.cpp ../src/install/ArchiveTool.cpp
  ../src/core/Log.cpp ../src/core/HostProcess.cpp)
target_include_directories(test_ToolUpdatesDialog PRIVATE ../src ${CMAKE_BINARY_DIR}/include)
target_link_libraries(test_ToolUpdatesDialog PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME test_ToolUpdatesDialog COMMAND test_ToolUpdatesDialog)
set_tests_properties(test_ToolUpdatesDialog PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${_qt_plugins}")

add_executable(test_AnvilLodConfig test_AnvilLodConfig.cpp)
target_include_directories(test_AnvilLodConfig PRIVATE ../src)
target_link_libraries(test_AnvilLodConfig PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_AnvilLodConfig COMMAND test_AnvilLodConfig)
