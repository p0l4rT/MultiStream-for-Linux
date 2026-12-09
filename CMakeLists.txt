cmake_minimum_required(VERSION 3.16)
project(obs-multistream VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# --- Dependencies -----------------------------------------------------------
# libobs + obs-frontend-api come from the OBS install. When building against a
# Flatpak OBS the headers/libs live under the app's /files tree; pass
#   -DOBS_ROOT=/var/lib/flatpak/app/com.obsproject.Studio/.../files
# and we locate them there. Otherwise we fall back to pkg-config / system.

if(DEFINED OBS_ROOT)
  message(STATUS "Using OBS_ROOT=${OBS_ROOT}")
  set(OBS_INCLUDE "${OBS_ROOT}/include/obs")
  set(OBS_LIBDIR  "${OBS_ROOT}/lib")
  # simde/ and other third-party headers live directly under include/.
  add_library(libobs SHARED IMPORTED)
  set_target_properties(libobs PROPERTIES
    IMPORTED_LOCATION "${OBS_LIBDIR}/libobs.so"
    INTERFACE_INCLUDE_DIRECTORIES "${OBS_INCLUDE};${OBS_ROOT}/include")
  add_library(obs-frontend-api SHARED IMPORTED)
  set_target_properties(obs-frontend-api PROPERTIES
    IMPORTED_LOCATION "${OBS_LIBDIR}/libobs-frontend-api.so"
    INTERFACE_INCLUDE_DIRECTORIES "${OBS_INCLUDE}")
  # mbedTLS (bundled with OBS) for decrypting the CEF cookie store.
  add_library(mbedcrypto SHARED IMPORTED)
  set_target_properties(mbedcrypto PROPERTIES
    IMPORTED_LOCATION "${OBS_LIBDIR}/libmbedcrypto.so"
    INTERFACE_INCLUDE_DIRECTORIES "${OBS_ROOT}/include")
  set(OBS_LIBRARIES libobs obs-frontend-api mbedcrypto)
else()
  find_package(libobs REQUIRED)
  find_package(obs-frontend-api REQUIRED)
  find_package(MbedTLS QUIET)
  set(OBS_LIBRARIES OBS::libobs OBS::obs-frontend-api)
  if(TARGET MbedTLS::mbedcrypto)
    list(APPEND OBS_LIBRARIES MbedTLS::mbedcrypto)
  else()
    list(APPEND OBS_LIBRARIES mbedcrypto)
  endif()
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui Network)
find_package(CURL REQUIRED)
find_package(SQLite3 REQUIRED)

# --- Target -----------------------------------------------------------------
add_library(${PROJECT_NAME} MODULE
  src/plugin-main.cpp
  src/config.cpp
  src/stream-engine.cpp
  src/vertical.cpp
  src/profile-encoder.cpp
  src/tiktok/tiktok-api.cpp
  src/tiktok/tiktok-session.cpp
  src/tiktok/tiktok-live.cpp
  src/tiktok/tiktok-login.cpp
  src/tiktok/tiktok-browser.cpp
  src/twitch/twitch.cpp
  src/kick/kick.cpp
  src/ui/multistream-dock.cpp
  src/ui/channel-dialog.cpp
  src/ui/golive-dialog.cpp
  src/ui/oauth-connect.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE src)
target_link_libraries(${PROJECT_NAME} PRIVATE
  ${OBS_LIBRARIES}
  Qt6::Widgets Qt6::Core Qt6::Gui Qt6::Network
  CURL::libcurl
  SQLite3::SQLite3
)

set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "")

# Install into the per-user OBS plugin layout: <plugin>/bin/64bit/<name>.so
install(TARGETS ${PROJECT_NAME}
  LIBRARY DESTINATION "${PROJECT_NAME}/bin/64bit")
install(DIRECTORY data/
  DESTINATION "${PROJECT_NAME}/data")
