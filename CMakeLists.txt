cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "") # otherwise the plugin only runs on the macOS version it was built on
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no Visual C++ Redistributable needed
project(SoftReese VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8) # sources are UTF-8
endif()

# JUCE is downloaded automatically; to use a local copy: -DJUCE_PATH=C:/JUCE
if(JUCE_PATH)
  add_subdirectory(${JUCE_PATH} juce)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.12 GIT_SHALLOW ON)
  FetchContent_MakeAvailable(juce)
endif()

juce_add_plugin(SoftReese COMPANY_NAME "Andrei" PLUGIN_MANUFACTURER_CODE Andr PLUGIN_CODE Srse IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE
  FORMATS VST3 AU Standalone PRODUCT_NAME "SoftReese" VST3_CATEGORIES Instrument Synth)
target_sources(SoftReese PRIVATE Source/PluginProcessor.cpp)
target_compile_definitions(SoftReese PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(SoftReese PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

enable_testing()
foreach(tool render tests)
  juce_add_console_app(${tool})
  target_sources(${tool} PRIVATE tools/${tool}.cpp Source/PluginProcessor.cpp)
  target_compile_definitions(${tool} PRIVATE JucePlugin_Name="SoftReese" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
  target_link_libraries(${tool} PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
  # predictable path: build/bin/render(.exe)
  set_target_properties(${tool} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/bin>")
endforeach()
add_test(NAME tests COMMAND tests)
