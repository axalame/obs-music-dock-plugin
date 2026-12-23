cmake_minimum_required(VERSION 3.28)
project(obs-music-dock VERSION 2.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Optional path to prebuilt OBS SDK tree (produced by GitHub Actions):
#   <OBS_SDK_DIR>/include   (obs.h, obs-module.h, obs-frontend-api.h, obs-config.h, ...)
#   <OBS_SDK_DIR>/lib       (obs.lib, obs-frontend-api.lib)
set(OBS_SDK_DIR "" CACHE PATH "Path to OBS SDK directory with include/ and lib/")

find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

add_library(${PROJECT_NAME} MODULE
  src/plugin-main.cpp
  src/settings.h
  src/settings.cpp
  src/accent_color.h
  src/accent_color.cpp
  src/media_controller.h
  src/media_controller.cpp
  src/http_server.h
  src/http_server.cpp
  src/twir_sync.h
  src/twir_sync.cpp
  src/dock_widget.h
  src/dock_widget.cpp
)

set_target_properties(${PROJECT_NAME} PROPERTIES
  PREFIX ""
  OUTPUT_NAME "obs-music-dock"
)

target_include_directories(${PROJECT_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  UNICODE
  _UNICODE
  _WIN32_WINNT=0x0A00
  PLUGIN_VERSION="${PROJECT_VERSION}"
)

if(MSVC)
  target_compile_options(${PROJECT_NAME} PRIVATE
    /utf-8
    /W3
    /EHsc
    /bigobj
    /MP
  )
endif()

if(OBS_SDK_DIR)
  if(NOT EXISTS "${OBS_SDK_DIR}/include/libobs/obs-module.h" AND NOT EXISTS "${OBS_SDK_DIR}/include/obs-module.h")
    message(FATAL_ERROR "OBS_SDK_DIR '${OBS_SDK_DIR}' is missing obs-module.h")
  endif()
  target_include_directories(${PROJECT_NAME} PRIVATE
    "${OBS_SDK_DIR}/include"
    "${OBS_SDK_DIR}/include/libobs"
  )
  target_link_libraries(${PROJECT_NAME} PRIVATE
    "${OBS_SDK_DIR}/lib/obs.lib"
    "${OBS_SDK_DIR}/lib/obs-frontend-api.lib"
  )
else()
  find_package(libobs REQUIRED)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    OBS::libobs
    OBS::frontend-api
  )
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE
  Qt6::Core
  Qt6::Widgets
  windowsapp
  windowscodecs
  winhttp
  bcrypt
  ole32
  ws2_32
  crypt32
)

# Install in OBS 33+ flat plugin layout:
#   obs-music-dock/
#     obs-music-dock.dll
#     data/
#       index.html
#       overlay.html
#       locale/*.ini
install(TARGETS ${PROJECT_NAME}
  RUNTIME DESTINATION "obs-music-dock"
  LIBRARY DESTINATION "obs-music-dock"
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/data/"
  DESTINATION "obs-music-dock/data"
)
