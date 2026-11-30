cmake_minimum_required(VERSION 3.24 FATAL_ERROR)

project(score_addon_ltc LANGUAGES CXX)

# Use the Avendish the host (ossia score) provides; otherwise fetch it.
find_package(Avendish QUIET)
if(NOT Avendish_FOUND)
  include(FetchContent)
  FetchContent_Declare(
    Avendish
    GIT_REPOSITORY "https://github.com/celtera/avendish"
    GIT_TAG 11f3f3d085ccd4693101ed72687e0683880c275b)
  FetchContent_Populate(Avendish)
  list(APPEND CMAKE_PREFIX_PATH "${avendish_SOURCE_DIR}")
  find_package(Avendish REQUIRED)
endif()

# Standalone Max/MSP externals link the static CRT (/MT) on Windows, as the
# official max-sdk-base requires: set it before the libraries are created so
# every target of the external shares one runtime (mixing /MT and /MD trips MSVC
# with LNK2038). Inside ossia score (in-tree or through its SDK) the add-on is
# linked into score, which uses the DLL runtime (/MD), so it keeps the host's.
# (CMP0091 is NEW via cmake_minimum_required.)
if(MSVC AND AVND_ENABLE_MAX AND NOT COMMAND avnd_score_plugin_add)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(ltc.cmake)
include(xwax.cmake)

if(COMMAND score_common_setup)
  score_common_setup()
endif()

# Object dependencies, linked so they reach the score base target / every back-end.
add_library(ltc_deps INTERFACE)
target_link_libraries(ltc_deps INTERFACE ltc::ltc xwax::xwax)
# Standalone back-ends compile generated sources (in the build tree) that include
# the object headers by their in-repo path (e.g. <LTC/LTC.hpp>); carry the addon
# root so those resolve. Score builds add it via score's own machinery.
target_include_directories(ltc_deps INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
# SDK builds provide the Qt headers through score_lib_base instead of a Qt target
if(TARGET Qt::Core)
  target_link_libraries(ltc_deps INTERFACE Qt::Core)
elseif(TARGET Qt6::Core)
  target_link_libraries(ltc_deps INTERFACE Qt6::Core)
endif()

avnd_addon_init(NAME score_addon_ltc)

avnd_addon_object(
  BASE score_addon_ltc C_NAME ltc_generator CLASS LTCGenerator NAMESPACE ao
  DEPENDENCIES ltc_deps
  SOURCES LTC/LTC.hpp LTC/LTC.cpp LTC/LtcEncoder.hpp LTC/LtcEncoder.cpp)

avnd_addon_object(
  BASE score_addon_ltc C_NAME avnd_xwax_dvs CLASS XWaxDVS NAMESPACE ao
  DEPENDENCIES ltc_deps
  SOURCES LTC/XWax.hpp LTC/XWax.cpp LTC/DvsDecoder.hpp LTC/DvsDecoder.cpp)

avnd_addon_object(
  BASE score_addon_ltc C_NAME ltc_input CLASS LTCInput NAMESPACE ao
  DEPENDENCIES ltc_deps
  SOURCES LTC/LTCInput.hpp LTC/LtcDecoder.hpp LTC/LtcDecoder.cpp)

# The LTC sync endpoint: score's audio device sends and receives timecode
if(AVND_ADDON_SCORE AND TARGET score_plugin_sync)
  target_sources(score_addon_ltc PRIVATE
    LTC/LtcEndpoint.hpp LTC/LtcEndpoint.cpp
    LTC/DvsEndpoint.hpp LTC/DvsEndpoint.cpp
    LTC/LtcSyncFactory.hpp LTC/LtcSyncFactory.cpp)
  target_link_libraries(score_addon_ltc PRIVATE ltc_deps score_plugin_sync score_plugin_audio)
  string(APPEND AVND_ADDITIONAL_CLASSES "#include <LTC/LtcSyncFactory.hpp>\n")
  string(APPEND AVND_CUSTOM_FACTORIES "::ao::ltc_sync_factories(fx, ctx, key);\n")

  if(SCORE_TESTING AND COMMAND score_add_test)
    score_add_test(score_addon_ltc_sync_loopback
      SOURCES tests/LtcSyncLoopbackTest.cpp LTC/LtcDecoder.cpp LTC/LtcEncoder.cpp
              LTC/LtcEndpoint.cpp
      LIBS ltc_deps ossia)
    score_add_test(score_addon_ltc_input
      SOURCES tests/LtcInputTest.cpp LTC/LtcDecoder.cpp LTC/LtcEncoder.cpp
              LTC/LtcEndpoint.cpp
      LIBS ltc_deps ossia)
    score_add_test(score_addon_ltc_varispeed
      SOURCES tests/LtcVarispeedTest.cpp LTC/LTC.cpp LTC/LtcDecoder.cpp LTC/LtcEncoder.cpp
      LIBS ltc_deps ossia)
    score_add_test(score_addon_ltc_generator
      SOURCES tests/LtcGeneratorTest.cpp LTC/LTC.cpp LTC/LtcDecoder.cpp LTC/LtcEncoder.cpp
      LIBS ltc_deps ossia)
    score_add_test(score_addon_ltc_decoder
      SOURCES tests/LtcDecoderTest.cpp LTC/LtcDecoder.cpp
      LIBS ltc_deps ossia)
    score_add_test(score_addon_ltc_dvs_clock
      SOURCES tests/DvsClockTest.cpp LTC/DvsDecoder.cpp LTC/DvsEndpoint.cpp LTC/XWax.cpp
      LIBS ltc_deps ossia)
  endif()
endif()

if(COMMAND score_register_license)
  if(NOT LTC_LIBRARY)
    score_register_license(libltc URL "https://github.com/x42/libltc" FILES "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/libltc/COPYING")
  endif()
  score_register_license(xwax URL "https://xwax.org" NOTICES "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/xwax/timecoder.h")
endif()

avnd_addon_finalize(NAME score_addon_ltc UUID d62cfa0c-e539-4b8d-aca8-d3674862a5d2 VERSION 1)
