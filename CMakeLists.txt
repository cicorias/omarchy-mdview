cmake_minimum_required(VERSION 3.21)
project(omarchy-mdview LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus WebEngineCore Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omarchy-mdview_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omarchy-mdview_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omarchy-mdview_core STATIC ${omarchy-mdview_sources})
target_include_directories(omarchy-mdview_core PUBLIC src)
target_link_libraries(omarchy-mdview_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::WebEngineCore)
target_compile_options(omarchy-mdview_core PUBLIC -Wall -Wextra)

add_executable(omarchy-mdview src/main.cpp src/resources.qrc)
target_link_libraries(omarchy-mdview PRIVATE omarchy-mdview_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(omarchy-mdview_tests tests/omarchy-mdview_tests.cpp src/resources.qrc)
target_link_libraries(omarchy-mdview_tests PRIVATE omarchy-mdview_core Qt6::Test)
add_test(NAME omarchy-mdview_tests COMMAND omarchy-mdview_tests)
# Containers (CI, makepkg in Docker) often can't give Chromium its sandbox; the
# tests' diagrams come from the tests themselves.
set_tests_properties(omarchy-mdview_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTWEBENGINE_DISABLE_SANDBOX=1")

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omarchy-mdview RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omarchy-mdview.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omarchy-mdview.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omarchy-mdview)
# Mermaid is compiled into the binary, so its MIT notice ships beside the app's.
install(FILES src/mermaid/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omarchy-mdview RENAME mermaid-LICENSE)
