cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

# The dock and the "Office app missing" popups need both of these.
option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)
# PDFium is on by default on Windows and macOS (Office export renders through it).
set(_pdfium_default ON)
option(
  ENABLE_PDFIUM
  "Build the PDFium-based PDF backend (downloads PDFium pinned in buildspec.json)"
  ${_pdfium_default}
)
option(OOS_BUILD_TESTS "Build layout-test, the self-check for the scroll layout maths" OFF)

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
set_target_properties(
  ${CMAKE_PROJECT_NAME}
  PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE src third_party/miniz)
# Vendored third-party C: don't let its warnings fail the build.
set_source_files_properties(third_party/miniz/miniz.c PROPERTIES COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>")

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
    src/render/text-overlay.cpp
    src/render/text-overlay.hpp
    src/document/document.hpp
    src/document/document-factory.cpp
    src/document/placeholder-document.cpp
    src/document/placeholder-document.hpp
    src/document/pptx-media.cpp
    src/document/pptx-media.hpp
    src/document/ooxml-readonly.cpp
    src/document/ooxml-readonly.hpp
    third_party/miniz/miniz.c
    third_party/miniz/miniz.h
    src/util/file-watcher.cpp
    src/util/file-watcher.hpp
    src/ui/control-dock.cpp
    src/ui/control-dock.hpp
    src/ui/office-check.cpp
    src/ui/office-check.hpp
    src/ui/overlay-dialog.cpp
    src/ui/overlay-dialog.hpp
    src/ui/progress-toast.cpp
    src/ui/progress-toast.hpp
    src/ui/thumbnail-window.cpp
    src/ui/thumbnail-window.hpp
)

# --- Platform Office backends -------------------------------------------------
if(OS_WINDOWS)
  target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE
      src/document/office-win/com-helpers.cpp
      src/document/office-win/com-helpers.hpp
      src/document/office-win/image-sequence-document.cpp
      src/document/office-win/image-sequence-document.hpp
      src/document/office-win/office-com-document.cpp
      src/document/office-win/office-com-document.hpp
  )
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ole32 oleaut32 uuid windowscodecs)
elseif(OS_MACOS)
  target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE
      src/document/office-mac/image-sequence-mac.hpp
      src/document/office-mac/image-sequence-mac.mm
      src/document/office-mac/office-mac-document.hpp
      src/document/office-mac/office-mac-document.mm
  )
  set_source_files_properties(
    src/document/office-mac/office-mac-document.mm
    src/document/office-mac/image-sequence-mac.mm
    PROPERTIES COMPILE_FLAGS "-fobjc-arc"
  )
  target_link_libraries(
    ${CMAKE_PROJECT_NAME}
    PRIVATE
      "$<LINK_LIBRARY:FRAMEWORK,Foundation.framework>"
      "$<LINK_LIBRARY:FRAMEWORK,AppKit.framework>"
      "$<LINK_LIBRARY:FRAMEWORK,ScriptingBridge.framework>"
      "$<LINK_LIBRARY:FRAMEWORK,ImageIO.framework>"
      "$<LINK_LIBRARY:FRAMEWORK,CoreGraphics.framework>"
  )
endif()

# --- PDF backend ----------------------------------------------------------------
# Prebuilt, BSD-licensed PDFium from bblanchon/pdfium-binaries. Version, file and
# SHA-256 are pinned in buildspec.json; set PDFIUM_ROOT to use a local copy instead.
if(ENABLE_PDFIUM)
  set(PDFIUM_ROOT "" CACHE PATH "Local prebuilt PDFium (include/, lib/, bin/); empty = download")
  if(NOT PDFIUM_ROOT)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/buildspec.json" _spec)
    string(JSON _pdfium GET "${_spec}" dependencies pdfium)
    string(JSON _pdfium_version GET "${_pdfium}" version)
    string(JSON _pdfium_url GET "${_pdfium}" baseUrl)
    if(OS_WINDOWS)
      set(_pdfium_platform windows-x64)
    else()
      set(_pdfium_platform macos)
    endif()
    string(JSON _pdfium_file GET "${_pdfium}" files ${_pdfium_platform})
    string(JSON _pdfium_hash GET "${_pdfium}" hashes ${_pdfium_platform})
    string(REPLACE "/" "-" _pdfium_dir "pdfium-${_pdfium_version}-${_pdfium_platform}")
    set(_pdfium_root "${CMAKE_CURRENT_SOURCE_DIR}/.deps/${_pdfium_dir}")

    if(NOT EXISTS "${_pdfium_root}/include/fpdfview.h")
      set(_pdfium_archive "${CMAKE_CURRENT_SOURCE_DIR}/.deps/${_pdfium_dir}.tgz")
      message(STATUS "Downloading PDFium ${_pdfium_version} (${_pdfium_file})")
      file(
        DOWNLOAD "${_pdfium_url}/${_pdfium_version}/${_pdfium_file}" "${_pdfium_archive}"
        EXPECTED_HASH SHA256=${_pdfium_hash}
        STATUS _pdfium_status
      )
      list(GET _pdfium_status 0 _pdfium_error)
      if(_pdfium_error)
        file(REMOVE "${_pdfium_archive}")
        message(FATAL_ERROR "PDFium download failed: ${_pdfium_status}")
      endif()
      file(ARCHIVE_EXTRACT INPUT "${_pdfium_archive}" DESTINATION "${_pdfium_root}")
    endif()
    set(PDFIUM_ROOT_USED "${_pdfium_root}")
  else()
    set(PDFIUM_ROOT_USED "${PDFIUM_ROOT}")
  endif()

  find_path(PDFIUM_INCLUDE_DIR fpdfview.h PATHS "${PDFIUM_ROOT_USED}/include" REQUIRED NO_DEFAULT_PATH NO_CACHE)
  find_library(PDFIUM_LIBRARY NAMES pdfium pdfium.dll PATHS "${PDFIUM_ROOT_USED}/lib" REQUIRED NO_DEFAULT_PATH NO_CACHE)
  target_sources(
    ${CMAKE_PROJECT_NAME}
    PRIVATE src/document/pdf/pdfium-document.cpp src/document/pdf/pdfium-document.hpp
  )
  target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE "${PDFIUM_INCLUDE_DIR}")
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE "${PDFIUM_LIBRARY}")
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE HAVE_PDFIUM=1)

  if(OS_MACOS)
    # Bundle libpdfium.dylib (universal, install name @rpath/libpdfium.dylib)
    # into obs-office-source.plugin/Contents/Frameworks and sign it with the plugin.
    set(_pdfium_dylib "${PDFIUM_ROOT_USED}/lib/libpdfium.dylib")
    set_target_properties(
      ${CMAKE_PROJECT_NAME}
      PROPERTIES
        XCODE_EMBED_FRAMEWORKS "${_pdfium_dylib}"
        XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY YES
        XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY YES
        XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@loader_path/../Frameworks"
    )
  endif()

  if(OS_WINDOWS)
    # pdfium.dll sits next to the plugin DLL; OBS searches the plugin's own folder.
    set(_pdfium_dll "${PDFIUM_ROOT_USED}/bin/pdfium.dll")
    install(FILES "${_pdfium_dll}" DESTINATION "${CMAKE_PROJECT_NAME}/bin/64bit")
    add_custom_command(
      TARGET ${CMAKE_PROJECT_NAME}
      POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_pdfium_dll}" "$<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>"
      VERBATIM
    )
  endif()
endif()

if(OOS_BUILD_TESTS)
  add_executable(layout-test tests/layout-test.cpp src/render/layout.cpp)
  target_include_directories(layout-test PRIVATE src)
endif()

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
