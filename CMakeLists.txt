cmake_minimum_required(VERSION 3.22)
project(PuShadow LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(CUSTOM_OUTPUT_DIR "" CACHE PATH "Directory for the application and launcher")
if(NOT WIN32 AND NOT CUSTOM_OUTPUT_DIR)
  set(CUSTOM_OUTPUT_DIR "$ENV{HOME}/Desktop")
endif()

add_library(imgui STATIC
    dependencies/imgui/imgui.cpp
    dependencies/imgui/imgui_draw.cpp
    dependencies/imgui/imgui_tables.cpp
    dependencies/imgui/imgui_widgets.cpp
)

target_include_directories(imgui PUBLIC
    dependencies
    dependencies/imgui
)

if(WIN32)
  set(MINIFB_USE_OPENGL_API OFF CACHE BOOL "Use OpenGL in MiniFB" FORCE)
endif()
add_subdirectory(dependencies/minifb EXCLUDE_FROM_ALL)

include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
foreach(format OBJ GLTF FBX COLLADA PLY STL)
  set(ASSIMP_BUILD_${format}_IMPORTER ON CACHE BOOL "" FORCE)
endforeach()
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
FetchContent_Declare(assimp
  URL https://codeload.github.com/assimp/assimp/tar.gz/refs/tags/v6.0.4
  URL_HASH SHA256=afa5487efdd285661afa842c85187cd8c541edad92e8d4aa85be4fca7476eccc
)
FetchContent_Declare(stb
  URL https://codeload.github.com/nothings/stb/tar.gz/f0569113c93ad095470c54bf34a17b36646bbbb5
  URL_HASH SHA256=4d05c96640ae3a8cbdafdad8d344b50ce610802f78aee80154acdb8e266282e0
)
FetchContent_MakeAvailable(assimp stb)

add_library(model_import STATIC src/ModelImport.cpp)
target_include_directories(model_import PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(model_import PRIVATE assimp::assimp)

option(PUSHADOW_BUILD_TESTS "Build PuShadow's tests" OFF)
if(PUSHADOW_BUILD_TESTS)
  enable_testing()
  add_executable(model_import_tests tests/ModelImportTests.cpp)
  target_include_directories(model_import_tests PRIVATE src)
  target_link_libraries(model_import_tests PRIVATE model_import)
  add_test(NAME model_import COMMAND model_import_tests
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/triangle.gltf"
    "${CMAKE_CURRENT_BINARY_DIR}/model-import-fixtures")
endif()

set(
  APP_SOURCES
  src/PuShadow.cpp
  dependencies/tinyfiledialogs.c
)

if(WIN32)
  enable_language(RC)
  list(APPEND APP_SOURCES assets/app.rc)
endif()

add_executable(PuShadow ${APP_SOURCES})

target_include_directories(PuShadow PRIVATE dependencies)
target_compile_options(PuShadow PRIVATE
  "$<$<COMPILE_LANG_AND_ID:C,GNU,Clang>:-O3;-ffast-math;-Wno-deprecated-declarations>"
  "$<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang>:-O3;-ffast-math;-Wno-deprecated-declarations>"
)

if(WIN32)
  set(PUSHADOW_OPENMP_DEFAULT OFF)
else()
  set(PUSHADOW_OPENMP_DEFAULT ON)
endif()
option(PUSHADOW_ENABLE_OPENMP "Enable OpenMP rendering" ${PUSHADOW_OPENMP_DEFAULT})
if(PUSHADOW_ENABLE_OPENMP)
  find_package(OpenMP)
  if(OpenMP_CXX_FOUND)
    if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      target_compile_options(PuShadow PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fopenmp>)
      target_link_options(PuShadow PRIVATE -fopenmp)
    else()
      target_link_libraries(PuShadow PRIVATE OpenMP::OpenMP_CXX)
    endif()
  endif()
endif()

target_link_libraries(PuShadow PRIVATE
    minifb
    imgui
    model_import
)

if(WIN32)
  target_include_directories(PuShadow PRIVATE assets)
  target_link_libraries(PuShadow PRIVATE comdlg32 ole32 shell32 uuid)
  if(MINGW)
    target_link_options(PuShadow PRIVATE -static)
  endif()
endif()

if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
  if(CUSTOM_OUTPUT_DIR)
    set(PUBLISH_ARGS -OutputDirectory "${CUSTOM_OUTPUT_DIR}")
  endif()
  add_custom_target(PuShadowDesktop ALL
    COMMAND powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass
      -File "${CMAKE_CURRENT_SOURCE_DIR}/assets/Publish-PuShadow.ps1"
      -Executable "$<TARGET_FILE:PuShadow>" -CMake "${CMAKE_COMMAND}" ${PUBLISH_ARGS}
    DEPENDS PuShadow
    COMMENT "Publishing PuShadow.exe and its Windows shortcut"
    VERBATIM
  )
elseif(WIN32 AND CUSTOM_OUTPUT_DIR)
  add_custom_target(PuShadowDesktop ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CUSTOM_OUTPUT_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:PuShadow>" "${CUSTOM_OUTPUT_DIR}/"
    DEPENDS PuShadow
    VERBATIM
  )
elseif(UNIX AND NOT APPLE)
  file(MAKE_DIRECTORY "${CUSTOM_OUTPUT_DIR}")
  set(USER_HOME "$ENV{HOME}")
  file(MAKE_DIRECTORY "${USER_HOME}/.local/share/icons" "${USER_HOME}/.local/share/applications")

  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/PuShadow.desktop.in"
    "${USER_HOME}/.local/share/applications/PuShadow.desktop"
    @ONLY
  )

  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/fat_pusheen.png"
    "${USER_HOME}/.local/share/icons/PuShadow.png"
    COPYONLY
  )

  add_custom_command(TARGET PuShadow POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:PuShadow> "${CUSTOM_OUTPUT_DIR}/PuShadow"
    COMMENT "Copying binary to ${CUSTOM_OUTPUT_DIR}"
  )
endif()


