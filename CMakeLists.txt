cmake_minimum_required(VERSION 3.22)
project(Mp3Sampler VERSION 2.0.0)

include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.4
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(Mp3Sampler
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  FORMATS VST3
  PRODUCT_NAME "Mp3Sampler"
  COMPANY_NAME "Mp3Sampler"
  PLUGIN_MANUFACTURER_CODE Mpsm
  PLUGIN_CODE Mp3s
  VST3_CATEGORIES Instrument Sampler)

target_sources(Mp3Sampler PRIVATE Source/Plugin.cpp)
target_compile_definitions(Mp3Sampler PUBLIC
  JUCE_USE_MP3AUDIOFORMAT=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_compile_options(Mp3Sampler PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(Mp3Sampler PRIVATE
  juce::juce_audio_utils juce::juce_audio_formats
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)
