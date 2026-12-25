cmake_minimum_required(VERSION 3.14)
project(MIDSL VERSION 1.0.0)

if(NOT DEFINED IPLUG2_DIR)
  set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/iPlug2" CACHE PATH "iPlug2 root directory")
endif()

include(${IPLUG2_DIR}/iPlug2.cmake)
find_package(iPlug2 REQUIRED)

include_directories("${IPLUG2_DIR}/Dependencies/Extras/nlohmann")
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/PEGTL/include")

iplug_add_plugin(${PROJECT_NAME}
  SOURCES
    MIDSL.cpp
    MIDSL.h
    resources/resource.h
  RESOURCES
    resources/fonts/Roboto-Regular.ttf
  WEB_RESOURCES
    resources/web/index.html
    resources/web/editor.js
    resources/web/THIRD_PARTY_LICENSES.txt
  LINK
    iPlug2::Extras::IWebViewControl
)

if(WIN32)
  foreach(target MIDSL-app MIDSL-vst2 MIDSL-vst3 MIDSL-clap MIDSL-aax)
    if(TARGET ${target})
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/resources/web"
          "$<TARGET_FILE_DIR:${target}>/web"
        VERBATIM
      )
    endif()
  endforeach()
endif()
