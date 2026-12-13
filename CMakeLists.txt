cmake_minimum_required(VERSION 3.15)
project(3D_renderer LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

if(NOT DEFINED CUSTOM_OUTPUT_DIR OR "${CUSTOM_OUTPUT_DIR}" STREQUAL "")
  if(WIN32)
    file(TO_CMAKE_PATH "$ENV{USERPROFILE}/Desktop" CUSTOM_OUTPUT_DIR)
  else()
    set(CUSTOM_OUTPUT_DIR "$ENV{HOME}/Desktop")
  endif()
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

add_subdirectory(dependencies/minifb)

set(
  APP_SOURCES
  src/3D_renderer.cpp
  dependencies/tinyfiledialogs.c
)

if(WIN32)
  list(APPEND APP_SOURCES assets/app.rc)
endif()

add_executable(3D_renderer ${APP_SOURCES})

target_include_directories(3D_renderer PRIVATE dependencies)
target_compile_options(3D_renderer PRIVATE -O3 -march=native -ffast-math -Wno-deprecated-declarations)

find_package(OpenMP)
if(OpenMP_CXX_FOUND)
  target_link_libraries(3D_renderer PRIVATE OpenMP::OpenMP_CXX)
endif()

target_link_libraries(3D_renderer PRIVATE
    minifb
    imgui
)

if (WIN32)
  target_link_libraries(3D_renderer PRIVATE comdlg32 ole32)
endif()

file(MAKE_DIRECTORY "${CUSTOM_OUTPUT_DIR}")

if(WIN32)
  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/3D_renderer.url.in"
    "${CMAKE_CURRENT_BINARY_DIR}/3D_renderer.url"
    @ONLY
  )

  add_custom_command(TARGET 3D_renderer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:3D_renderer> "${CUSTOM_OUTPUT_DIR}/3D_renderer.exe"
    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_BINARY_DIR}/3D_renderer.url" "${CUSTOM_OUTPUT_DIR}/3D_renderer.url"
    COMMENT "Copying Windows executable and shortcut to ${CUSTOM_OUTPUT_DIR}"
  )

elseif(UNIX AND NOT APPLE)
  set(USER_HOME "$ENV{HOME}")
  file(MAKE_DIRECTORY "${USER_HOME}/.local/share/icons" "${USER_HOME}/.local/share/applications")

  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/3D_renderer.desktop.in"
    "${USER_HOME}/.local/share/applications/3D_renderer.desktop"
    @ONLY
  )

  configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/fat_pusheen.png"
    "${USER_HOME}/.local/share/icons/3D_renderer.png"
    COPYONLY
  )

  add_custom_command(TARGET 3D_renderer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:3D_renderer> "${CUSTOM_OUTPUT_DIR}/3D_renderer"
    COMMENT "Copying binary to ${CUSTOM_OUTPUT_DIR}"
  )
endif()


