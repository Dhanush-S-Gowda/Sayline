cmake_minimum_required(VERSION 3.28)
project(Sayline VERSION 0.5.0 LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJC)  # here, for every folder: llama.cpp has it too
    enable_language(OBJCXX)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(CTest)
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Network)
if(UNIX AND NOT APPLE)
    find_package(Qt6 6.7 REQUIRED COMPONENTS DBus)
endif()
option(SAYLINE_CORE_ONLY "Build protocol tests without the desktop dependencies" OFF)
if(NOT SAYLINE_CORE_ONLY)
    add_subdirectory(engine)
    find_package(Qt6 6.7 REQUIRED COMPONENTS Quick QuickControls2 Multimedia WebSockets)
    # Everything but main(), so tests can link the same objects.
    add_library(sayline-core OBJECT src/controller.cpp src/controller.h src/formatterworker.cpp src/formatterworker.h
        src/transcript.cpp src/transcript.h src/pastekeys.cpp src/pastekeys.h src/runtime.cpp src/runtime.h
        src/clipboardwriter.cpp src/clipboardwriter.h
        src/wordlist.cpp src/wordlist.h src/desktop.cpp src/desktop.h src/setup.cpp src/setup.h)
    target_include_directories(sayline-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sayline-core PUBLIC sayline-engine Qt6::Gui Qt6::Quick Qt6::Network
        Qt6::Multimedia Qt6::WebSockets)
    # One file per system (desktop.h).
    if(WIN32)
        target_sources(sayline-core PRIVATE src/desktop_windows.cpp)
        target_link_libraries(sayline-core PRIVATE user32)
        target_compile_definitions(sayline-core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    elseif(APPLE)
        target_sources(sayline-core PRIVATE src/desktop_mac.mm)
        target_link_libraries(sayline-core PRIVATE "-framework AppKit" "-framework ApplicationServices" "-framework Carbon")
        target_compile_options(sayline-core PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    else()
        target_sources(sayline-core PRIVATE src/desktop_linux.cpp src/desktop_x11.cpp src/desktop_x11.h)
        target_link_libraries(sayline-core PUBLIC Qt6::DBus)
        find_package(X11)
        if(TARGET X11::X11 AND TARGET X11::Xext AND X11_Xshape_FOUND)
            target_compile_definitions(sayline-core PRIVATE SAYLINE_X11)
            target_link_libraries(sayline-core PRIVATE X11::X11 X11::Xext)
        else()
            message(WARNING "libX11 and libXext headers not found: no shortcut or click-through on X11")
        endif()
    endif()
    qt_add_executable(sayline src/main.cpp)
    qt_add_resources(sayline overlay PREFIX "/" FILES
        qml/Main.qml qml/NotchShape.qml qml/TranscriptView.qml qml/StopButton.qml qml/WordsButton.qml
        qml/WordsWindow.qml qml/TextButton.qml qml/WordField.qml qml/SetupWindow.qml qml/SetupItem.qml qml/SetupLabel.qml
        qml/Waveform.qml qml/BusyDots.qml qml/CheckMark.qml qml/WarningGlyph.qml qml/Spring.qml qml/DemoModel.qml
        packaging/focus.js sound.mp3 sayline-icon.ico)
    target_link_libraries(sayline PRIVATE sayline-core Qt6::Quick Qt6::QuickControls2)
    if(WIN32)
        target_sources(sayline PRIVATE packaging/windows/sayline.rc)
        set_target_properties(sayline PROPERTIES WIN32_EXECUTABLE TRUE)
    elseif(APPLE)
        target_sources(sayline PRIVATE packaging/macos/Sayline.icns)
        set_source_files_properties(packaging/macos/Sayline.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        set_target_properties(sayline PROPERTIES MACOSX_BUNDLE TRUE OUTPUT_NAME Sayline
            MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist
            MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
            MACOSX_BUNDLE_ICON_FILE Sayline.icns
            MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
    endif()
    install(TARGETS sayline RUNTIME DESTINATION bin BUNDLE DESTINATION .)
    if(UNIX AND NOT APPLE)
        install(FILES packaging/org.sayline.Sayline.desktop DESTINATION share/applications)
        install(FILES packaging/icons/org.sayline.Sayline.png DESTINATION share/icons/hicolor/256x256/apps)
    endif()
endif()

if(NOT SAYLINE_CORE_ONLY AND UNIX AND NOT APPLE)
    install(DIRECTORY packaging/kwin-shortcut/ DESTINATION share/kwin/scripts/sayline-shortcut)
    # Resolve the prefix at INSTALL time, so --prefix and DESTDIR are respected.
    install(CODE [[
        set(service_dir "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/share/dbus-1/services")
        file(MAKE_DIRECTORY "${service_dir}")
        set(executable "${CMAKE_INSTALL_PREFIX}/bin/sayline")
        string(REPLACE "\\" "\\\\" executable "${executable}")
        string(REPLACE "\"" "\\\"" executable "${executable}")
        set(unit_dir "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/share/systemd/user")
        file(MAKE_DIRECTORY "${unit_dir}")
        file(WRITE "${unit_dir}/sayline-history-cleanup.service"
            "[Unit]\nDescription=Remove Sayline transcripts older than 24 hours\n[Service]\nType=oneshot\nExecStart=\"${executable}\" --prune-history\n")
        file(WRITE "${unit_dir}/sayline-history-cleanup.timer"
            "[Unit]\nDescription=Hourly Sayline transcript retention check\n[Timer]\nOnCalendar=hourly\nPersistent=true\n[Install]\nWantedBy=timers.target\n")
        file(WRITE "${service_dir}/org.sayline.Sayline.service"
            "[D-BUS Service]\nName=org.sayline.Sayline\nExec=\"${executable}\" --background\n")
    ]])
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
