cmake_minimum_required(VERSION 3.20)
project(Termi-nous VERSION 0.1.34 LANGUAGES CXX)
set(TERMINOUS_PRERELEASE "")
if(TERMINOUS_PRERELEASE)
    set(TERMINOUS_DISPLAY_VERSION "${PROJECT_VERSION} ${TERMINOUS_PRERELEASE}")
    set(TERMINOUS_FILE_VERSION "${PROJECT_VERSION}-${TERMINOUS_PRERELEASE}")
else()
    set(TERMINOUS_DISPLAY_VERSION "${PROJECT_VERSION}")
    set(TERMINOUS_FILE_VERSION "${PROJECT_VERSION}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TERMINOUS_TESTS_ONLY "Build only portable core unit tests" OFF)
option(TERMINOUS_SANITIZE "Build everything with AddressSanitizer (out-of-bounds access, use after free)" OFF)
option(TERMINOUS_TEST_HOOKS "Let the live tests read AI agents' codes and answer for the user: never in a build given out" OFF)
option(TERMINOUS_FUZZ "Build the libFuzzer target (tests/fuzz_main.cpp); needs TERMINOUS_SANITIZE" OFF)

if(TERMINOUS_SANITIZE AND MSVC)
    # Every target, plugins too, so that memory passed between them is checked on both sides. Edit and Continue and
    # the run-time checks don't go with it.
    add_compile_options(/fsanitize=address /Zi)
    add_link_options(/INCREMENTAL:NO /DEBUG)
    string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/ZI" "/Zi" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    # Its run-time library, next to the programs.
    get_filename_component(TERMINOUS_MSVC_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    file(GLOB TERMINOUS_ASAN_DLLS "${TERMINOUS_MSVC_BIN}/clang_rt.asan_*dynamic-x86_64.dll")
    file(COPY ${TERMINOUS_ASAN_DLLS} DESTINATION ${CMAKE_BINARY_DIR})
endif()
if(TERMINOUS_FUZZ AND MSVC)
    # Coverage for libFuzzer to steer by, in every library it calls into, not only the file with its entry point.
    add_compile_options(/fsanitize-coverage=inline-8bit-counters /fsanitize-coverage=edge
                        /fsanitize-coverage=trace-cmp /fsanitize-coverage=trace-div)
endif()

if(MSVC AND NOT TERMINOUS_SANITIZE)
    # Checks on indirect calls and return addresses, which make a memory bug harder to use, and extra checks at build
    # time. The .pdb files next to the programs turn the offsets in errors.log into lines; they aren't installed.
    add_compile_options("$<$<CONFIG:Release,RelWithDebInfo>:/guard:cf;/sdl;/Z7;/bigobj>")
    add_link_options("$<$<CONFIG:Release,RelWithDebInfo>:/guard:cf;/CETCOMPAT;/DEBUG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>")
endif()
# The version is also in the .rc file, which Visual Studio's own project builds without CMake.
file(STRINGS src/Termi-nous.rc TERMINOUS_RC_VERSION REGEX "VALUE \"ProductVersion\"")
if(NOT TERMINOUS_RC_VERSION MATCHES "${PROJECT_VERSION}")
    message(FATAL_ERROR "src/Termi-nous.rc isn't for version ${PROJECT_VERSION}:${TERMINOUS_RC_VERSION}")
endif()

function(terminous_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# Portable core library (VT emulator, JSONC parser, Config, Workspace layout).
add_library(terminous_core STATIC
    src/Json.cpp
    src/Terminal.cpp
    src/Config.cpp
    src/SettingsDirectory.cpp
    src/Session.cpp
    src/PacedWriter.cpp
    src/SyncGate.cpp
    src/KittyKeys.cpp
    src/Images.cpp
    src/Folds.cpp
    src/Elevated.cpp
    src/AgentAccess.cpp
    src/MoreSettings.cpp
    src/AgentPipe.cpp
    src/Autostart.cpp
    src/SearchAll.cpp
    src/PaneDiff.cpp
    src/Theme.cpp
    src/IconPack.cpp
    src/Accessibility.cpp
    src/Secrets.cpp
    src/SecretVault.cpp
    src/AuditLog.cpp
    src/ErrorLog.cpp
    src/ConnectionBook.cpp
    src/SettingsRepository.cpp
    src/HostLookup.cpp
    src/ShellIntegration.cpp
    src/WtImport.cpp
    src/Workspace.cpp
    src/BannerLayout.cpp
    src/PaneGrid.cpp
    src/FileSearch.cpp
    src/ShellPaths.cpp
    src/AiServers.cpp
    src/Timezone.cpp
    src/Paste.cpp
    src/Updater.cpp
)
target_include_directories(terminous_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
terminous_warnings(terminous_core)
if(MSVC)
    target_compile_definitions(terminous_core PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
endif()
if(WIN32)
    target_link_libraries(terminous_core PUBLIC ole32 oleaut32)  # Windows Search, through OLE DB
    target_link_libraries(terminous_core PUBLIC winhttp bcrypt msi)  # updates from the GitHub releases
endif()

# Each plugin's workings, as a static library, so that the tests can use them without loading the DLL.
add_library(tn_serial STATIC plugins/serial/SerialConfig.cpp plugins/serial/SerialPorts.cpp plugins/serial/SerialSession.cpp)
target_include_directories(tn_serial PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/serial)
target_link_libraries(tn_serial PUBLIC terminous_core)
terminous_warnings(tn_serial)

add_library(tn_ssh STATIC plugins/ssh/SshConfig.cpp plugins/ssh/Tunnels.cpp plugins/ssh/SshCommon.cpp
    plugins/ssh/Sftp.cpp plugins/ssh/SftpDrag.cpp plugins/ssh/SshKeys.cpp plugins/ssh/PrSync.cpp)
target_include_directories(tn_ssh PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ssh)
target_link_libraries(tn_ssh PUBLIC terminous_core)
if(WIN32)
    target_link_libraries(tn_ssh PUBLIC advapi32)
endif()
terminous_warnings(tn_ssh)

add_library(tn_folders STATIC plugins/FolderKit.cpp)
target_link_libraries(tn_folders PUBLIC terminous_core)
terminous_warnings(tn_folders)

add_library(tn_agents STATIC plugins/agents/Agents.cpp plugins/agents/AgentFiles.cpp)
target_include_directories(tn_agents PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/agents)
target_link_libraries(tn_agents PUBLIC tn_folders)
terminous_warnings(tn_agents)

add_library(tn_containers STATIC plugins/containers/Containers.cpp)
target_include_directories(tn_containers PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/containers)
target_link_libraries(tn_containers PUBLIC terminous_core)
terminous_warnings(tn_containers)

add_library(tn_cloud STATIC plugins/cloud/CloudDiscovery.cpp)
target_include_directories(tn_cloud PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/cloud)
target_link_libraries(tn_cloud PUBLIC terminous_core)
terminous_warnings(tn_cloud)

add_library(tn_everything STATIC plugins/everything/EverythingIpc.cpp)
target_include_directories(tn_everything PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/everything)
target_link_libraries(tn_everything PUBLIC terminous_core)
if(WIN32)
    target_link_libraries(tn_everything PUBLIC ole32 oleaut32)
endif()
terminous_warnings(tn_everything)

add_library(tn_vault STATIC plugins/vault/VaultParse.cpp)
target_include_directories(tn_vault PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/vault)
target_link_libraries(tn_vault PUBLIC terminous_core)
terminous_warnings(tn_vault)

add_library(tn_ftp STATIC plugins/ftp/FtpCore.cpp)
target_include_directories(tn_ftp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/ftp)
target_link_libraries(tn_ftp PUBLIC terminous_core)
terminous_warnings(tn_ftp)

add_library(tn_python STATIC plugins/python/Pythons.cpp)
target_include_directories(tn_python PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/python)
terminous_warnings(tn_python)
add_library(tn_dosbox STATIC plugins/dosbox/DosBox.cpp)
target_include_directories(tn_dosbox PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/dosbox)
target_link_libraries(tn_dosbox PUBLIC tn_folders)
terminous_warnings(tn_dosbox)

add_library(tn_telnet STATIC plugins/telnet/Telnet.cpp plugins/telnet/TelnetHosts.cpp)
target_include_directories(tn_telnet PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/telnet)
target_link_libraries(tn_telnet PUBLIC terminous_core)
terminous_warnings(tn_telnet)

add_library(tn_inspector STATIC plugins/inspector/Structured.cpp plugins/inspector/Markdown.cpp
            plugins/inspector/Highlight.cpp plugins/inspector/Rtf.cpp)
target_include_directories(tn_inspector PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/inspector)
terminous_warnings(tn_inspector)

add_library(tn_transfer STATIC plugins/transfer/FileTransfer.cpp)
target_include_directories(tn_transfer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/transfer)
target_link_libraries(tn_transfer PRIVATE terminous_core)
terminous_warnings(tn_transfer)

add_library(tn_rdp STATIC plugins/rdp/RdpHosts.cpp)
target_include_directories(tn_rdp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/rdp)
target_link_libraries(tn_rdp PUBLIC terminous_core)
terminous_warnings(tn_rdp)

add_library(tn_vnc STATIC plugins/vnc/Rfb.cpp plugins/vnc/Inflate.cpp plugins/vnc/VncHosts.cpp)
target_include_directories(tn_vnc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/vnc)
target_link_libraries(tn_vnc PUBLIC terminous_core bcrypt)
terminous_warnings(tn_vnc)

add_library(tn_ai STATIC plugins/assistant/AiCore.cpp plugins/assistant/Markdown.cpp)
target_include_directories(tn_ai PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/assistant)
target_link_libraries(tn_ai PUBLIC terminous_core)
terminous_warnings(tn_ai)

add_library(tn_tftp STATIC plugins/tftp/Tftp.cpp)
target_include_directories(tn_tftp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/tftp)
target_link_libraries(tn_tftp PUBLIC terminous_core)
terminous_warnings(tn_tftp)

add_library(tn_rcon STATIC plugins/rcon/RconCore.cpp)
target_include_directories(tn_rcon PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/rcon)
target_link_libraries(tn_rcon PUBLIC terminous_core)
terminous_warnings(tn_rcon)

add_library(tn_webconsoles STATIC plugins/webconsoles/WcCore.cpp)
target_include_directories(tn_webconsoles PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/webconsoles)
target_link_libraries(tn_webconsoles PUBLIC terminous_core)
terminous_warnings(tn_webconsoles)

add_library(tn_scanner STATIC plugins/scanner/Scan.cpp)
target_include_directories(tn_scanner PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/scanner)
target_link_libraries(tn_scanner PUBLIC terminous_core ws2_32 iphlpapi dnsapi winhttp)
terminous_warnings(tn_scanner)

add_library(tn_netmap STATIC plugins/netmap/Map.cpp plugins/netmap/Snmp.cpp plugins/netmap/Controllers.cpp)
target_include_directories(tn_netmap PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/plugins/netmap)
target_link_libraries(tn_netmap PUBLIC terminous_core tn_scanner ws2_32 winhttp bcrypt crypt32)
terminous_warnings(tn_netmap)

# Native Win32 + Direct2D/DirectWrite GUI executable (Windows only).
if(WIN32 AND NOT TERMINOUS_TESTS_ONLY)
    add_executable(Termi-nous WIN32
        src/main.cpp
        src/AppWindow.cpp
        src/DetachedWindow.cpp
        src/KeyHook.cpp
        src/PluginHost.cpp
        src/AgentHost.cpp
        src/AgentBox.cpp
        src/AppUpdate.cpp
        src/HostClockWindow.cpp
        src/HelpWindow.cpp
        src/LoadingScreen.cpp
        src/Plugins.cpp
        src/FindFiles.cpp
        src/CredentialsDialog.cpp
        src/SettingsRepositoryDialog.cpp
        src/AllHostsDialog.cpp
        src/SettingsDialog.cpp
        src/TabBar.cpp
        src/Renderer.cpp
        src/Termi-nous.rc
    )
    target_link_libraries(Termi-nous PRIVATE
        terminous_core
        tn_inspector
        d2d1
        dwrite
        dwmapi
        uxtheme
        shlwapi
        shell32
        comctl32
        comdlg32
        windowscodecs
        ole32
        oleaut32
        uiautomationcore
        advapi32
        user32
        gdi32
    )
    terminous_warnings(Termi-nous)
    target_sources(Termi-nous PRIVATE src/Termi-nous.manifest)
    target_compile_definitions(Termi-nous PRIVATE TERMINOUS_VERSION="${TERMINOUS_DISPLAY_VERSION}")
    if(TERMINOUS_TEST_HOOKS)
        if(NOT TERMINOUS_SANITIZE)
            message(FATAL_ERROR "TERMINOUS_TEST_HOOKS is for test builds (TERMINOUS_SANITIZE) only")
        endif()
        # Lets tests/live_agent_access_test.py read codes and answer questions. Never in a build that is given out: it
        # lets a program in without the user.
        target_compile_definitions(Termi-nous PRIVATE TERMINOUS_TEST_HOOKS)
    endif()

    # What AI agents run to control Termi-nous.
    add_executable(termi-nous-agent src/AgentClient.cpp)
    target_link_libraries(termi-nous-agent PRIVATE terminous_core shell32)
    terminous_warnings(termi-nous-agent)
    add_dependencies(Termi-nous termi-nous-agent)

    # What the Help button on errors opens: help\<name>.md next to the program. Copied again when it changes.
    function(terminous_help name file)
        configure_file(${CMAKE_CURRENT_SOURCE_DIR}/${file} ${CMAKE_BINARY_DIR}/help/${name}.md COPYONLY)
        install(FILES ${CMAKE_BINARY_DIR}/help/${name}.md DESTINATION help)
    endfunction()
    terminous_help(termi-nous HELP.MD)

    # The guide for AI agents, next to termi-nous-agent.exe, whose "help" prints it. With the header a skill needs, it is
    # one too: docs/agent-guide.md is its text, with its link to another page made to work outside docs.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS docs/agent-guide.md)
    file(READ docs/agent-guide.md AGENT_GUIDE)
    string(REPLACE "](ai-agents.md)" "](https://github.com/LukeBoland/Termi-nous/blob/main/docs/ai-agents.md)" AGENT_GUIDE "${AGENT_GUIDE}")
    configure_file(src/SKILL.md.in ${CMAKE_BINARY_DIR}/SKILL.md @ONLY NEWLINE_STYLE LF)
    install(FILES ${CMAKE_BINARY_DIR}/SKILL.md DESTINATION .)

    # Plugins: DLLs in the "plugins" folder next to the program, built with it.
    function(terminous_plugin target output)
        terminous_help(${output} plugins/${output}/HELP.MD)
        configure_file(${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.rc.in ${CMAKE_BINARY_DIR}/rc/${output}.rc @ONLY)
        add_library(${target} SHARED ${ARGN} ${CMAKE_BINARY_DIR}/rc/${output}.rc)
        target_link_libraries(${target} PRIVATE terminous_core comctl32 comdlg32 shell32 ole32 user32 gdi32)
        set_target_properties(${target} PROPERTIES OUTPUT_NAME ${output}
                              RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins)
        terminous_warnings(${target})
        add_dependencies(Termi-nous ${target})
        install(TARGETS ${target} RUNTIME DESTINATION plugins)
    endfunction()

    terminous_plugin(plugin_tftp tftp plugins/tftp/TftpPlugin.cpp plugins/tftp/TftpWindow.cpp)
    target_link_libraries(plugin_tftp PRIVATE tn_tftp)
    terminous_plugin(plugin_gitbash gitbash plugins/gitbash/GitBashPlugin.cpp)
    terminous_plugin(plugin_python python plugins/python/PythonPlugin.cpp)
    target_link_libraries(plugin_python PRIVATE tn_python advapi32 version)
    terminous_plugin(plugin_serial serial plugins/serial/SerialPlugin.cpp plugins/serial/SerialDialog.cpp)
    target_link_libraries(plugin_serial PRIVATE tn_serial tn_transfer setupapi)
    terminous_plugin(plugin_telnet telnet plugins/telnet/TelnetPlugin.cpp plugins/telnet/TelnetDialog.cpp)
    target_link_libraries(plugin_telnet PRIVATE tn_telnet tn_transfer)
    terminous_plugin(plugin_ssh ssh plugins/ssh/SshPlugin.cpp plugins/ssh/AskPassBroker.cpp plugins/ssh/SshDialog.cpp plugins/ssh/SshKeysDialog.cpp plugins/ssh/FilesPanel.cpp plugins/ssh/PrSyncDialog.cpp)
    target_link_libraries(plugin_ssh PRIVATE tn_ssh d2d1 dwrite comctl32 advapi32)
    terminous_plugin(plugin_agents agents plugins/agents/AgentsPlugin.cpp plugins/agents/CommandLinesDialog.cpp
    plugins/agents/CustomAgentsDialog.cpp)
    target_link_libraries(plugin_agents PRIVATE tn_agents)
    terminous_plugin(plugin_containers containers plugins/containers/ContainersPlugin.cpp)
    target_link_libraries(plugin_containers PRIVATE tn_containers)
    terminous_plugin(plugin_cloud cloud plugins/cloud/CloudPlugin.cpp plugins/cloud/CloudDialog.cpp)
    target_link_libraries(plugin_cloud PRIVATE tn_cloud)
    terminous_plugin(plugin_inspector inspector plugins/inspector/InspectorPlugin.cpp)
    target_link_libraries(plugin_inspector PRIVATE tn_inspector comctl32 uxtheme shell32)
    terminous_plugin(plugin_everything everything plugins/everything/EverythingPlugin.cpp)
    target_link_libraries(plugin_everything PRIVATE tn_everything)
    terminous_plugin(plugin_vault vault plugins/vault/VaultPlugin.cpp)
    target_link_libraries(plugin_vault PRIVATE tn_vault advapi32)
    terminous_plugin(plugin_ftp ftp plugins/ftp/FtpPlugin.cpp plugins/ftp/FtpClient.cpp)
    target_link_libraries(plugin_ftp PRIVATE tn_ftp ws2_32 secur32 crypt32)
    # The FTP client against a real server: run by tests/ftp_client_test.py, which starts one.
    add_executable(ftp_client_test tests/ftp_client_test.cpp plugins/ftp/FtpClient.cpp)
    target_link_libraries(ftp_client_test PRIVATE tn_ftp ws2_32 secur32 crypt32)
    terminous_warnings(ftp_client_test)
    # A stand-in for DOSBox, for the DOSBox plugin's live test.
    add_executable(fake_dosbox WIN32 tests/fake_dosbox.cpp)
    target_link_libraries(fake_dosbox PRIVATE shell32 user32)
    target_compile_definitions(fake_dosbox PRIVATE UNICODE _UNICODE)
    terminous_warnings(fake_dosbox)
    # A stand-in for Ollama's command line, for the AI Agents tab's live test of local models.
    add_executable(fake_ollama tests/fake_ollama.cpp)
    terminous_warnings(fake_ollama)
    add_executable(fake_ai_server tests/fake_ai_server.cpp)
    terminous_warnings(fake_ai_server)
    # A telnet peer that sends and receives files, for the file transfer live tests.
    add_executable(xfer_peer tests/xfer_peer.cpp)
    target_link_libraries(xfer_peer PRIVATE tn_transfer ws2_32)
    terminous_warnings(xfer_peer)
    terminous_plugin(plugin_rdp rdp plugins/rdp/RdpPlugin.cpp plugins/rdp/RdpDialog.cpp plugins/rdp/RdpControl.cpp)
    target_link_libraries(plugin_rdp PRIVATE tn_rdp advapi32 ole32 oleaut32)
    terminous_plugin(plugin_vnc vnc plugins/vnc/VncPlugin.cpp plugins/vnc/VncDialog.cpp plugins/vnc/VncView.cpp)
    target_link_libraries(plugin_vnc PRIVATE tn_vnc ws2_32 advapi32)
    terminous_plugin(plugin_assistant assistant plugins/assistant/AssistantPlugin.cpp plugins/assistant/AiHttp.cpp)
    target_link_libraries(plugin_assistant PRIVATE tn_ai winhttp advapi32 comctl32 uxtheme)
    terminous_plugin(plugin_dosbox dosbox plugins/dosbox/DosBoxPlugin.cpp)
    target_link_libraries(plugin_dosbox PRIVATE tn_dosbox advapi32)
    terminous_plugin(plugin_rcon rcon plugins/rcon/RconPlugin.cpp plugins/rcon/RconClient.cpp plugins/rcon/RconDialog.cpp)
    target_link_libraries(plugin_rcon PRIVATE tn_rcon ws2_32 advapi32)
    terminous_plugin(plugin_webconsoles webconsoles plugins/webconsoles/WcPlugin.cpp plugins/webconsoles/WcView.cpp plugins/webconsoles/WcDialog.cpp)
    target_link_libraries(plugin_webconsoles PRIVATE tn_webconsoles advapi32)
    terminous_plugin(plugin_scanner scanner plugins/scanner/ScannerPlugin.cpp plugins/scanner/ServicesDialog.cpp)
    target_link_libraries(plugin_scanner PRIVATE tn_scanner)
    terminous_plugin(plugin_netmap netmap plugins/netmap/NetmapPlugin.cpp plugins/netmap/MapView.cpp plugins/netmap/MapDialogs.cpp)
    target_link_libraries(plugin_netmap PRIVATE tn_netmap tn_scanner d2d1 dwrite uxtheme comctl32)
endif()

# Microsoft's pseudoconsole next to the programs, used for local sessions instead of Windows' older one when it is
# there (see third_party/conpty/README.md). x64 only, as that is all that is checked in.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")
    set(TERMINOUS_CONPTY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/conpty/x64)
    add_custom_target(conpty_files ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${TERMINOUS_CONPTY_DIR}/conpty.dll ${TERMINOUS_CONPTY_DIR}/OpenConsole.exe
                ${CMAKE_BINARY_DIR}
        COMMENT "Copying ConPTY (conpty.dll, OpenConsole.exe)")
    if(TARGET Termi-nous)
        add_dependencies(Termi-nous conpty_files)
    endif()
endif()

# Unit test suite.
enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_compile_definitions(core_tests PRIVATE TN_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(core_tests PRIVATE terminous_core tn_tftp tn_serial tn_telnet tn_ssh tn_agents tn_containers tn_cloud tn_everything tn_vault tn_ftp tn_dosbox tn_inspector tn_transfer tn_rdp tn_vnc tn_ai tn_rcon tn_webconsoles tn_python tn_scanner tn_netmap)
if(WIN32)
    # The assistant's HTTP, against a stand-in for a local model's server on loopback.
    target_sources(core_tests PRIVATE plugins/assistant/AiHttp.cpp)
    target_link_libraries(core_tests PRIVATE winhttp)
    # The window that shows AI agents' codes, opened and closed over and over; and the command they run.
    target_sources(core_tests PRIVATE src/AgentBox.cpp)
    target_link_libraries(core_tests PRIVATE comctl32 user32 gdi32)
endif()
if(TARGET termi-nous-agent)
    add_dependencies(core_tests termi-nous-agent)
endif()
terminous_warnings(core_tests)
add_test(NAME core_tests COMMAND core_tests)

# The Markdown reader against the CommonMark specification's examples (run by hand: markdown_spec spec.json [-v]).
add_executable(markdown_spec tests/markdown_spec.cpp)
target_link_libraries(markdown_spec PRIVATE tn_inspector)
terminous_warnings(markdown_spec)

# Robustness: every parser of outside input given edge cases and seeded mutations (tests/fuzz_targets.h), checked by
# the debug heap for overruns and leaks, or by AddressSanitizer.
add_executable(robustness_tests tests/robustness_tests.cpp)
target_link_libraries(robustness_tests PRIVATE terminous_core tn_tftp tn_telnet tn_serial tn_dosbox tn_everything tn_ssh tn_agents tn_containers tn_cloud
                      tn_vault tn_ftp tn_inspector tn_transfer tn_rdp tn_vnc tn_ai tn_rcon tn_webconsoles tn_python tn_scanner tn_netmap)
terminous_warnings(robustness_tests)
add_test(NAME robustness_tests COMMAND robustness_tests)

if(TERMINOUS_FUZZ AND MSVC)
    add_executable(fuzz_targets tests/fuzz_main.cpp)
    target_link_libraries(fuzz_targets PRIVATE terminous_core tn_tftp tn_telnet tn_serial tn_dosbox tn_everything tn_ssh tn_agents tn_containers tn_cloud
                          tn_vault tn_ftp tn_inspector tn_transfer tn_rdp tn_vnc tn_ai tn_rcon tn_webconsoles tn_python tn_scanner tn_netmap)
    target_compile_options(fuzz_targets PRIVATE /fsanitize=fuzzer)
    target_link_options(fuzz_targets PRIVATE /fsanitize=fuzzer)
endif()

# The plugin API's contract, both sides: each plugin DLL against a stand-in host, and PluginManager through a probe
# plugin, with null pointers, guarded buffers, and loading and unloading over and over.
if(TARGET Termi-nous)
    add_library(probe_plugin SHARED tests/probe_plugin.cpp)
    target_link_libraries(probe_plugin PRIVATE terminous_core comctl32 shell32 ole32 user32)
    set_target_properties(probe_plugin PROPERTIES OUTPUT_NAME probe RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_plugins)
    add_executable(plugin_contract_tests tests/plugin_contract_tests.cpp src/Plugins.cpp src/CredentialsDialog.cpp)
    target_link_libraries(plugin_contract_tests PRIVATE terminous_core comctl32 user32 advapi32 ole32 shell32 ws2_32)
    terminous_warnings(plugin_contract_tests)
    add_dependencies(plugin_contract_tests Termi-nous probe_plugin)
    add_test(NAME plugin_contract_tests COMMAND plugin_contract_tests)
    add_test(NAME plugin_contract_self_test COMMAND plugin_contract_tests --self-test)
endif()

# Visual tests: that what a pane shows keeps the prompt and an AI agent's input box in view, through text sizes,
# scrolling and splits, checked without drawing.
add_executable(visual_tests tests/visual_tests.cpp)
target_link_libraries(visual_tests PRIVATE terminous_core)
target_compile_definitions(visual_tests PRIVATE TN_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")  # for tests/fake_agent.ps1
terminous_warnings(visual_tests)
add_test(NAME visual_tests COMMAND visual_tests)
if(TARGET conpty_files)
    add_dependencies(core_tests conpty_files)
    add_dependencies(visual_tests conpty_files)
endif()

# Windows MSI packaging through CPack and WiX (.NET tool v4/v5).
if(TARGET Termi-nous)
    install(TARGETS Termi-nous termi-nous-agent RUNTIME DESTINATION .)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE DESTINATION .)
    set_property(INSTALL "Termi-nous.exe" PROPERTY CPACK_START_MENU_SHORTCUTS "Termi-nous")
    if(TARGET conpty_files)
        install(FILES
            ${TERMINOUS_CONPTY_DIR}/conpty.dll
            ${TERMINOUS_CONPTY_DIR}/OpenConsole.exe
            DESTINATION .)
        install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/conpty/LICENSE DESTINATION third_party/conpty)
    endif()

    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
    if(MSVC AND NOT MSVC_REDIST_DIR)
        if(DEFINED ENV{VCToolsRedistDir} AND EXISTS "$ENV{VCToolsRedistDir}")
            file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" _tn_redist)
            string(REGEX REPLACE "/+$" "" _tn_redist "${_tn_redist}")
            set(MSVC_REDIST_DIR "${_tn_redist}" CACHE PATH "MSVC redistributable directory" FORCE)
        endif()
    endif()
    include(InstallRequiredSystemLibraries)

    # CPack's WIX generator converts .txt to RTF for the installer's license page.
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/LICENSE ${CMAKE_BINARY_DIR}/LICENSE.txt COPYONLY)
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_BINARY_DIR}/LICENSE.txt")

    if(TERMINOUS_PRERELEASE)
        set(CPACK_PACKAGE_NAME "Termi-nous ${TERMINOUS_DISPLAY_VERSION}")
    else()
        set(CPACK_PACKAGE_NAME "Termi-nous")
    endif()
    set(CPACK_PACKAGE_VENDOR "Luke Boland")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Drop-down native Windows terminal emulator")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "Termi-nous")
    set(CPACK_PACKAGE_FILE_NAME "Termi-nous-${TERMINOUS_FILE_VERSION}-win64")
    set(CPACK_GENERATOR "WIX")
    set(CPACK_WIX_VERSION 4)
    set(CPACK_WIX_UPGRADE_GUID "B4CD6EAE-257D-41B4-B0F8-8095A7EB00E8")
    set(CPACK_WIX_PRODUCT_ICON "${CMAKE_CURRENT_SOURCE_DIR}/src/Termi-nous.ico")
    set(CPACK_WIX_PROGRAM_MENU_FOLDER ".")
    set(CPACK_WIX_INSTALL_SCOPE "perMachine")
    set(CPACK_WIX_ARCHITECTURE "x64")
    include(CPack)
endif()
