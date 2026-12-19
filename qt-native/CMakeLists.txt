cmake_minimum_required(VERSION 3.21)

project(webtlp-qt
    VERSION 0.2.1
    DESCRIPTION "WebTILP-inspired TI link client (Qt 6 / Kirigami product path)"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(WEBTILP_FORCE_MOCK "Always use mock calculator I/O (no USB)" OFF)
option(WEBTILP_REQUIRE_KIRIGAMI "Fail configure if KF6 Kirigami is missing" OFF)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Test)
find_package(PkgConfig REQUIRED)

pkg_check_modules(TICABLES REQUIRED IMPORTED_TARGET ticables2)
pkg_check_modules(TICALCS REQUIRED IMPORTED_TARGET ticalcs2)
pkg_check_modules(TIFILES REQUIRED IMPORTED_TARGET tifiles2)
pkg_check_modules(TICONV REQUIRED IMPORTED_TARGET ticonv)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)

set(WEBTILP_HAVE_KIRIGAMI OFF)
find_package(KF6Kirigami QUIET)
if(KF6Kirigami_FOUND)
    set(WEBTILP_HAVE_KIRIGAMI ON)
    message(STATUS "KF6 Kirigami found — using Kirigami ApplicationWindow shell")
elseif(WEBTILP_REQUIRE_KIRIGAMI)
    message(FATAL_ERROR "KF6 Kirigami required (install libkirigami-dev / qml6-module-org-kde-kirigami)")
else()
    message(STATUS "KF6 Kirigami not found — using Qt Quick Controls shell (Kubuntu 26.04 target has Kirigami)")
endif()

if(WEBTILP_HAVE_KIRIGAMI)
    set(WEBTILP_MAIN_QML "qrc:/webtlp/MainKirigami.qml")
    set(WEBTILP_SHELL_QML qml/MainKirigami.qml)
else()
    set(WEBTILP_MAIN_QML "qrc:/webtlp/MainQuick.qml")
    set(WEBTILP_SHELL_QML qml/MainQuick.qml)
endif()

qt_add_executable(webtlp-qt
    src/main.cpp
    src/TiBridge.cpp
    src/TiBridge.h
    src/CalcFileModel.cpp
    src/CalcFileModel.h
    src/LocalFileModel.cpp
    src/LocalFileModel.h
    src/KeyTranslate.cpp
    src/KeyTranslate.h
    src/FileChecksum.cpp
    src/FileChecksum.h
)

qt_add_resources(webtlp-qt "webtlp_qml"
    PREFIX "/webtlp"
    BASE qml
    FILES
        qml/Theme.qml
        qml/HomeContent.qml
        qml/ConnectBar.qml
        qml/FileListPane.qml
        qml/TransferRail.qml
        qml/CompactButton.qml
        qml/ThemedDialog.qml
        qml/CeKeypad.qml
        ${WEBTILP_SHELL_QML}
)

target_include_directories(webtlp-qt PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(webtlp-qt PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    PkgConfig::TICABLES
    PkgConfig::TICALCS
    PkgConfig::TIFILES
    PkgConfig::TICONV
    PkgConfig::LIBUSB
)

if(WEBTILP_HAVE_KIRIGAMI)
    target_link_libraries(webtlp-qt PRIVATE KF6::Kirigami)
    target_compile_definitions(webtlp-qt PRIVATE WEBTILP_HAVE_KIRIGAMI=1)
endif()

if(WEBTILP_FORCE_MOCK)
    target_compile_definitions(webtlp-qt PRIVATE WEBTILP_FORCE_MOCK=1)
endif()

target_compile_definitions(webtlp-qt PRIVATE
    WEBTILP_MAIN_QML="${WEBTILP_MAIN_QML}"
    WEBTILP_VERSION="${PROJECT_VERSION}"
)

install(TARGETS webtlp-qt RUNTIME DESTINATION bin)
install(FILES packaging/org.webtlp.qt.desktop DESTINATION share/applications)
install(FILES packaging/udev/69-webtlp-qt.rules DESTINATION lib/udev/rules.d)

enable_testing()

qt_add_executable(webtlp-qt-tests
    tests/TestWebtilp.cpp
    src/TiBridge.cpp
    src/TiBridge.h
    src/CalcFileModel.cpp
    src/CalcFileModel.h
    src/LocalFileModel.cpp
    src/LocalFileModel.h
    src/KeyTranslate.cpp
    src/KeyTranslate.h
    src/FileChecksum.cpp
    src/FileChecksum.h
)
target_include_directories(webtlp-qt-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(webtlp-qt-tests PRIVATE
    WEBTILP_VERSION="${PROJECT_VERSION}"
    WEBTILP_FORCE_MOCK=1
)
target_link_libraries(webtlp-qt-tests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Test
    PkgConfig::TICABLES
    PkgConfig::TICALCS
    PkgConfig::TIFILES
    PkgConfig::TICONV
    PkgConfig::LIBUSB
)
add_test(NAME webtlp-qt-tests COMMAND webtlp-qt-tests)

message(STATUS "WebTILP Qt ${PROJECT_VERSION}")
message(STATUS "  Main QML: ${WEBTILP_MAIN_QML}")
message(STATUS "  Kirigami: ${WEBTILP_HAVE_KIRIGAMI}")
message(STATUS "  Force mock: ${WEBTILP_FORCE_MOCK}")
