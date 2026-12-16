cmake_minimum_required(VERSION 3.21)
# The DSP core, the CLI and the LADSPA plugin are plain C and build with the
# Makefile beside this file. This project is only the window: one Qt6/QML app in
# src/gui that drives bin/speechfit-ctl.
project(speechfit-gui VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Test)

# Everything but main.cpp goes into a static library so the tests link exactly
# the code the window runs.
file(GLOB speechfit_gui_sources CONFIGURE_DEPENDS src/gui/*.cpp src/gui/*.h)
list(REMOVE_ITEM speechfit_gui_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/gui/main.cpp)
add_library(speechfit_gui_core STATIC ${speechfit_gui_sources})
# src/ as well as src/gui: the meter struct the window reads is the one the DSP
# core writes (src/speechfit_dsp.h), so there is no second definition to drift.
target_include_directories(speechfit_gui_core PUBLIC src/gui ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(speechfit_gui_core PUBLIC Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick
                                             Qt6::QuickControls2)
target_compile_options(speechfit_gui_core PUBLIC -Wall -Wextra)

qt_add_executable(speechfit-gui src/gui/main.cpp)
target_link_libraries(speechfit-gui PRIVATE speechfit_gui_core)
target_compile_definitions(speechfit-gui PRIVATE SPEECHFIT_GUI_VERSION="${PROJECT_VERSION}")

set(speechfit_gui_qml_files
  Main.qml
  ChainTile.qml
  PresetRow.qml
  MeterBar.qml
  ActionButton.qml
  UserPresetEditor.qml
  Knob.qml
  ParamSlider.qml
  ToggleSwitch.qml
  PresetSelector.qml)
set(speechfit_gui_qml_sources "")
foreach(qml IN LISTS speechfit_gui_qml_files)
  set_source_files_properties(src/gui/${qml} PROPERTIES QT_RESOURCE_ALIAS ${qml})
  list(APPEND speechfit_gui_qml_sources src/gui/${qml})
endforeach()
# QML is compiled at build time, so a green build already means the QML parsed.
qt_add_qml_module(speechfit-gui
  URI SpeechFit
  VERSION 1.0
  RESOURCE_PREFIX /qt/qml
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/qml/SpeechFit
  QML_FILES ${speechfit_gui_qml_sources})

enable_testing()
add_executable(speechfit_gui_tests tests/gui_tests.cpp)
target_link_libraries(speechfit_gui_tests PRIVATE speechfit_gui_core Qt6::Test)
add_test(NAME speechfit_gui_tests COMMAND speechfit_gui_tests)
# Headless by property, not by whoever runs it: mock has no platform plugin, so
# an unset QT_QPA_PLATFORM aborts the test binary with no useful message.
set_tests_properties(speechfit_gui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The wiring, not the logic: this one loads src/gui/Main.qml and clicks it, so it
# needs a QGuiApplication and the software backend to render.
add_executable(speechfit_qml_wiring_tests tests/qml_wiring_tests.cpp)
target_link_libraries(speechfit_qml_wiring_tests PRIVATE speechfit_gui_core Qt6::Test)
target_compile_definitions(speechfit_qml_wiring_tests PRIVATE
  SPEECHFIT_GUI_QML_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/gui")
add_test(NAME speechfit_qml_wiring_tests COMMAND speechfit_qml_wiring_tests)
set_tests_properties(speechfit_qml_wiring_tests PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
