cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Versione minima di macOS")
project(Scaletta VERSION 0.3.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
if(DEFINED JUCE_DIR_LOCAL)
  add_subdirectory(${JUCE_DIR_LOCAL} juce)
else()
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.12 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
endif()
juce_add_gui_app(Scaletta PRODUCT_NAME "Scaletta" NEEDS_WEBVIEW2 TRUE NEEDS_WEB_BROWSER TRUE
  MICROPHONE_PERMISSION_ENABLED TRUE MICROPHONE_PERMISSION_TEXT "Serve per ascoltare i synth collegati alla scheda audio.")
target_sources(Scaletta PRIVATE src/Main.cpp)
juce_add_binary_data(ScalettaUI SOURCES ui/index.html ui/app.js ui/index.js ui/check_native_interop.js)
target_compile_definitions(Scaletta PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_ASIO=1 JUCE_WEB_BROWSER=1
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1 JUCE_USE_CURL=0)
target_link_libraries(Scaletta PRIVATE ScalettaUI juce::juce_audio_utils juce::juce_gui_extra
  juce::juce_recommended_config_flags)
