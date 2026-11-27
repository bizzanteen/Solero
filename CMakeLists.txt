cmake_minimum_required(VERSION 3.25)
project(solero VERSION 0.1.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Homebrew packages Qt modules in separate cellars (qtbase, qtsvg, ...). Add their
# opt prefixes so a clean reconfigure finds Qt6 (incl. Qt6::Svg) without -D flags.
# qtbase first (it provides moc/rcc tools). WebEngineWidgets pulls in Quick
# (qtdeclarative), WebChannel and Positioning, so add those cellars too. (The
# umbrella opt/qt is NOT used - its CoreTools target references a missing syncqt.)
foreach(_qtopt qtbase qtsvg qtwebengine qtdeclarative qtwebchannel qtpositioning mesa)
  if(EXISTS "/home/linuxbrew/.linuxbrew/opt/${_qtopt}")
    list(APPEND CMAKE_PREFIX_PATH "/home/linuxbrew/.linuxbrew/opt/${_qtopt}")
  endif()
endforeach()
# qtsvg's cmake config lives in its own cellar; point at it directly so the Svg
# component resolves on a clean reconfigure.
if(NOT Qt6Svg_DIR AND EXISTS "/home/linuxbrew/.linuxbrew/opt/qtsvg/lib/cmake/Qt6Svg")
  set(Qt6Svg_DIR "/home/linuxbrew/.linuxbrew/opt/qtsvg/lib/cmake/Qt6Svg")
endif()
# WebEngineWidgets + its deps each keep their cmake config in their own cellar
# (the keg-linked lib/cmake/Qt6Quick is incomplete). Point each _DIR at the cellar
# path that actually contains the Config.cmake so a clean reconfigure resolves them.
set(_solero_qt_dirs
  "Qt6Quick=opt/qtdeclarative/lib/cmake/Qt6Quick"
  "Qt6QuickWidgets=opt/qtdeclarative/lib/cmake/Qt6QuickWidgets"
  "Qt6Qml=opt/qtdeclarative/lib/cmake/Qt6Qml"
  "Qt6QmlModels=opt/qtdeclarative/lib/cmake/Qt6QmlModels"
  "Qt6QmlIntegration=opt/qtdeclarative/lib/cmake/Qt6QmlIntegration"
  "Qt6OpenGL=opt/qtbase/lib/cmake/Qt6OpenGL"
  "Qt6Concurrent=opt/qtbase/lib/cmake/Qt6Concurrent"
  "Qt6WebChannel=opt/qtwebchannel/lib/cmake/Qt6WebChannel"
  "Qt6Positioning=opt/qtpositioning/lib/cmake/Qt6Positioning"
  "Qt6WebEngineCore=opt/qtwebengine/lib/cmake/Qt6WebEngineCore"
  "Qt6WebEngineWidgets=opt/qtwebengine/lib/cmake/Qt6WebEngineWidgets")
foreach(_pair IN LISTS _solero_qt_dirs)
  string(REPLACE "=" ";" _kv "${_pair}")
  list(GET _kv 0 _mod)
  list(GET _kv 1 _rel)
  if(NOT ${_mod}_DIR AND EXISTS "/home/linuxbrew/.linuxbrew/${_rel}")
    set(${_mod}_DIR "/home/linuxbrew/.linuxbrew/${_rel}")
  endif()
endforeach()

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network Xml Svg Test Concurrent WebEngineWidgets WebChannel)

# Optional decompressors for the READ-ONLY savegame (.ess) parser: zlib for
# compressionType 1, LZ4 for compressionType 2 (Skyrim SE's default). Both are
# lightweight system libs - NOT a hard dependency. When one is missing, compressed
# saves degrade to header + screenshot only (pluginsReadable=false), never a crash.
# The variables propagate to the tests/ subdirectory (added below) so its
# test_SaveFile target compiles SaveFile.cpp with the same feature macros.
find_package(ZLIB)
find_package(BZip2 QUIET)
# LZ4 may live in the Homebrew cellar (not on the default search path); hint at it.
find_library(LZ4_LIBRARY NAMES lz4 liblz4
  HINTS /home/linuxbrew/.linuxbrew/lib /usr/lib64 /usr/lib)
find_path(LZ4_INCLUDE_DIR NAMES lz4.h
  HINTS /home/linuxbrew/.linuxbrew/include /usr/include)
set(SOLERO_SAVE_DEFS "")
set(SOLERO_SAVE_LIBS "")
set(SOLERO_SAVE_INCLUDES "")
if(ZLIB_FOUND)
  list(APPEND SOLERO_SAVE_DEFS SOLERO_HAVE_ZLIB)
  list(APPEND SOLERO_SAVE_LIBS ZLIB::ZLIB)
endif()
if(LZ4_LIBRARY AND LZ4_INCLUDE_DIR)
  list(APPEND SOLERO_SAVE_DEFS SOLERO_HAVE_LZ4)
  list(APPEND SOLERO_SAVE_LIBS ${LZ4_LIBRARY})
  list(APPEND SOLERO_SAVE_INCLUDES ${LZ4_INCLUDE_DIR})
endif()

# nlohmann/json header-only
include(FetchContent)
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
  DOWNLOAD_NO_EXTRACT TRUE
  DOWNLOAD_DIR ${CMAKE_BINARY_DIR}/include/nlohmann
)
FetchContent_MakeAvailable(json)

# libloot C++ wrapper (built from the upstream Rust source; requires the Rust
# toolchain (cargo) on PATH at build time). Pinned to a specific commit for
# reproducibility. For fast local iteration against a local clone, configure with
# -DFETCHCONTENT_SOURCE_DIR_LIBLOOT=/path/to/libloot (FetchContent's built-in
# override - no need to edit this file).
set(LIBLOOT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LIBLOOT_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libloot
  GIT_REPOSITORY https://github.com/loot/libloot.git
  GIT_TAG 41543ecec5e4e40a119d877ede4d502582c79de5
  GIT_SHALLOW FALSE
  SOURCE_SUBDIR cpp)
FetchContent_MakeAvailable(libloot)

set(SOLERO_SOURCES
  src/main.cpp
  src/app/Application.cpp
  src/app/SingleInstance.cpp
  src/app/Rebuild.cpp
  src/app/NxmRegister.cpp
  src/core/ModList.cpp
  src/core/StagingFolder.cpp
  src/core/OutputModMigration.cpp
  src/core/ShaderCache.cpp
  src/core/PluginList.cpp
  src/saves/SaveFile.cpp
  src/ui/SavesTab.cpp
  src/core/HealthCheck.cpp
  src/core/FileMove.cpp
  src/core/LoadOrderBackup.cpp
  src/core/Profile.cpp
  src/core/ProfileManager.cpp
  src/ai/AITransaction.cpp
  src/report/Redactor.cpp
  src/report/ReportSubmitter.cpp
  src/ipc/IPCServer.cpp
  src/ui/MainWindow.cpp
  src/ui/ReportDialog.cpp
  src/ui/ModListModel.cpp
  src/ui/ModListView.cpp
  src/ui/SearchableMenu.cpp
  src/ui/VersionDelegate.cpp
  src/ui/PluginListModel.cpp
  src/ui/PluginListView.cpp
  src/ui/ProblemsDialog.cpp
  src/ui/KeyboardShortcutsDialog.cpp
  src/ui/RequirementsDialog.cpp
  src/ui/NexusIdentifyDialog.cpp
  src/ui/BottomPanel.cpp
  src/ui/ModInfoWidget.cpp
  src/ui/SeparatorDialog.cpp
  src/ui/ExecutableDialog.cpp
  src/ui/SetupWizard.cpp
  src/ui/SetupPanel.cpp
  src/ui/SettingsDialog.cpp
  src/ui/WabbajackDialog.cpp
  src/core/AppConfig.cpp
  src/core/Log.cpp
  src/core/HostProcess.cpp
  src/deploy/Linker.cpp
  src/deploy/DeployRecord.cpp
  src/deploy/DeployJournal.cpp
  src/deploy/ConflictIndex.cpp
  src/deploy/DeployEngine.cpp
  src/deploy/ProfileArtifacts.cpp
  src/deploy/UnmanagedScanner.cpp
  src/ui/RightPane.cpp
  src/ui/ProgressModal.cpp
  src/ui/DownloadsTab.cpp
  src/ui/DataTab.cpp
  src/ui/ConflictsTab.cpp
  src/ui/InstallLayoutDialog.cpp
  src/ui/FileEditorDialog.cpp
  src/ui/ModFileTree.cpp
  src/ui/YamlHighlighter.cpp
  src/ui/LootRulesEditor.cpp
  src/loot/LootSorter.cpp
  src/loot/LootUserlist.cpp
  src/bethini/BethiniData.cpp
  src/bethini/BethiniWindow.cpp
  src/bethini/IniFile.cpp
  src/install/ArchiveTool.cpp
  src/install/StagingPathRepair.cpp
  src/install/GroupExistingMods.cpp
  src/install/ArchiveLocator.cpp
  src/install/DataDirDetector.cpp
  src/install/ModInstaller.cpp
  src/install/InstallSessionManager.cpp
  src/fomod/FomodCondition.cpp
  src/fomod/FomodEngine.cpp
  src/fomod/FomodSession.cpp
  src/fomod/FomodChoiceRecall.cpp
  src/fomod/FomodScanner.cpp
  src/patch/PatchScanner.cpp
  src/ui/PatchWizardDialog.cpp
  src/ui/FomodWizard.cpp
  src/tools/ToolStore.cpp
  src/tools/ToolRunner.cpp
  src/tools/ToolCatalog.cpp
  src/tools/ToolDownloader.cpp
  src/tools/ToolNameMap.cpp
  src/tools/ToolSetup.cpp
  src/tools/RadiumPrep.cpp
  src/tools/PrefixCertFix.cpp
  src/tools/PgpatcherConfig.cpp
  src/nexus/NxmHandler.cpp
  src/nexus/NexusApi.cpp
  src/nexus/MirrorPick.cpp
  src/nexus/DownloadManager.cpp
  src/nexus/DownloadWorker.cpp
  src/ui/NexusWebView.cpp
  src/ui/NexusCollectionGrid.cpp
  src/nexus/NexusCredentials.cpp
  src/ui/ToolSetupWizard.cpp
  src/ui/ToolUpdatesDialog.cpp
  src/ui/ToolsManagerDialog.cpp
  src/ui/ThemeAdapter.cpp
  src/ui/ThemeAdapter.h
  src/install/DependencyChecker.cpp
  src/install/PluginScanner.cpp
  src/install/PluginFlagEditor.cpp
  src/collections/CollectionPlan.cpp
  src/collections/CollectionFiles.cpp
  src/collections/CollectionProfile.cpp
  src/ui/CollectionPreviewDialog.cpp
  src/ui/CollectionInstall.cpp
  src/import/Mo2Importer.cpp
  src/io/ProfileManifest.cpp
  src/wabbajack/WabbajackEngine.cpp
  resources/resources.qrc
)

add_executable(solero ${SOLERO_SOURCES})
target_include_directories(solero PRIVATE src ${CMAKE_BINARY_DIR}/include ${SOLERO_SAVE_INCLUDES})
target_compile_definitions(solero PRIVATE ${SOLERO_SAVE_DEFS})
target_link_libraries(solero PRIVATE Qt6::Core Qt6::Widgets Qt6::Network Qt6::Xml Qt6::Svg Qt6::Concurrent Qt6::WebEngineWidgets Qt6::WebChannel libloot::libloot ${SOLERO_SAVE_LIBS})
if(BZip2_FOUND)
  target_compile_definitions(solero PRIVATE SOLERO_HAVE_BZIP2)
  target_link_libraries(solero PRIVATE BZip2::BZip2)
endif()


# Every successful local app build publishes the executable used by the shortcut.
# Publishing after linking keeps failed builds from replacing the launch target.
add_custom_command(TARGET solero POST_BUILD
  COMMAND ${CMAKE_COMMAND}
    "-DSOLERO_EXECUTABLE=$<TARGET_FILE:solero>"
    "-DSOLERO_LAUNCH_LINK=${CMAKE_CURRENT_SOURCE_DIR}/build-latest"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/scripts/publish-build.cmake"
  COMMENT "Updating Solero shortcut to the completed build"
  VERBATIM)

# ── Install rules (for Flatpak / AppImage / `cmake --install`) ────────────────
# App id is reverse-DNS after the GitHub owner (github.com/bizzanteen/Solero).
include(GNUInstallDirs)
set(SOLERO_APP_ID "io.github.bizzanteen.Solero")
install(TARGETS solero RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/${SOLERO_APP_ID}.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/${SOLERO_APP_ID}.metainfo.xml
        DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES resources/icons/solero-logo.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
        RENAME ${SOLERO_APP_ID}.svg)

enable_testing()
add_subdirectory(tests)
