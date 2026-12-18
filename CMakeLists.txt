cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

# The dock and the "Office app missing" popups need both of these.
option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)
option(ENABLE_PDFIUM "Build the PDFium-based PDF backend (needs third_party/pdfium)" OFF)

if(OS_LINUX)
  message(FATAL_ERROR "obs-office-source supports Windows and macOS only.")
endif()

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)
# plugin-support.h includes <util/base.h> for blogva's import linkage
target_link_libraries(plugin-support PRIVATE OBS::libobs)

find_package(obs-frontend-api REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)

find_package(Qt6 REQUIRED COMPONENTS Widgets Core)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets)
target_compile_options(
  ${CMAKE_PROJECT_NAME}
  PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
)
set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE src)

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/office-source.cpp
    src/office-source.hpp
    src/source-registry.cpp
    src/source-registry.hpp
    src/render/layout.cpp
    src/render/layout.hpp
    src/render/transition.cpp
    src/render/transition.hpp
    src/document/document.hpp
    src/document/document-factory.cpp
    src/document/placeholder-document.cpp
    src/document/placeholder-document.hpp
    src/util/file-watcher.cpp
    src/util/file-watcher.hpp
    src/ui/control-dock.cpp
    src/ui/control-dock.hpp
    src/ui/office-check.cpp
    src/ui/office-check.hpp
)

# --- Platform Office backends -------------------------------------------------
if(OS_WINDOWS)
  target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE src/document/office-win/office-com-document.cpp src/document/office-win/office-com-document.hpp
  )
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ole32 oleaut32 uuid)
elseif(OS_MACOS)
  target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE src/document/office-mac/office-mac-document.mm src/document/office-mac/office-mac-document.hpp
  )
  set_source_files_properties(src/document/office-mac/office-mac-document.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
  target_link_libraries(
    ${CMAKE_PROJECT_NAME}
    PRIVATE
      "$<LINK_LIBRARY:FRAMEWORK,Foundation.framework>"
      "$<LINK_LIBRARY:FRAMEWORK,AppKit.framework>"
      "$<LINK_LIBRARY:FRAMEWORK,ScriptingBridge.framework>"
  )
endif()

# --- PDF backend (phase P1) -------------------------------------------------
if(ENABLE_PDFIUM)
  set(PDFIUM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdfium" CACHE PATH "Prebuilt PDFium root")
  find_path(PDFIUM_INCLUDE_DIR fpdfview.h PATHS "${PDFIUM_ROOT}/include" REQUIRED NO_DEFAULT_PATH)
  find_library(PDFIUM_LIBRARY NAMES pdfium pdfium.dll PATHS "${PDFIUM_ROOT}/lib" REQUIRED NO_DEFAULT_PATH)
  target_sources(${CMAKE_PROJECT_NAME} PRIVATE src/document/pdf/pdfium-document.cpp src/document/pdf/pdfium-document.hpp)
  target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE "${PDFIUM_INCLUDE_DIR}")
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE "${PDFIUM_LIBRARY}")
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE HAVE_PDFIUM=1)
endif()

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
