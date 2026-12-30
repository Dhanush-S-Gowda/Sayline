cmake_minimum_required(VERSION 3.28)
project(Sayline VERSION 0.5.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(CTest)
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Network DBus)
option(SAYLINE_CORE_ONLY "Build protocol tests without the desktop dependencies" OFF)
if(NOT SAYLINE_CORE_ONLY)
    add_subdirectory(engine)
    find_package(Qt6 6.7 REQUIRED COMPONENTS Quick QuickControls2 Multimedia WebSockets)
    # Everything but main(), so tests can link the same objects.
    add_library(sayline-core OBJECT src/controller.cpp src/controller.h src/formatterworker.cpp src/formatterworker.h
        src/transcript.cpp src/transcript.h src/pastekeys.cpp src/pastekeys.h src/runtime.cpp src/runtime.h
        src/clipboardwriter.cpp src/clipboardwriter.h)
    target_include_directories(sayline-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sayline-core PUBLIC sayline-engine Qt6::Gui Qt6::Network Qt6::DBus
        Qt6::Multimedia Qt6::WebSockets)
    qt_add_executable(sayline src/main.cpp)
    qt_add_resources(sayline overlay PREFIX "/" FILES
        qml/Main.qml qml/NotchShape.qml qml/TranscriptView.qml qml/StopButton.qml qml/WordsButton.qml
        qml/Waveform.qml qml/BusyDots.qml qml/CheckMark.qml qml/WarningGlyph.qml qml/Spring.qml qml/DemoModel.qml
        packaging/focus.js sound.mp3 sayline-icon.ico)
    target_link_libraries(sayline PRIVATE sayline-core Qt6::Quick Qt6::QuickControls2)
    install(TARGETS sayline RUNTIME DESTINATION bin)
    install(FILES packaging/org.sayline.Sayline.desktop DESTINATION share/applications)
    install(FILES packaging/icons/org.sayline.Sayline.png DESTINATION share/icons/hicolor/256x256/apps)
endif()

if(NOT SAYLINE_CORE_ONLY)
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
