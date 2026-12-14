cmake_minimum_required(VERSION 3.15)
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


