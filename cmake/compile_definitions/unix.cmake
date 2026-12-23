# unix specific compile definitions
# put anything here that applies to both linux and macos

include_directories(SYSTEM ${CURL_INCLUDE_DIRS})
list(APPEND SUNSHINE_EXTERNAL_LIBRARIES
        ${CURL_LIBRARIES})

# add install prefix to assets path if not already there (Linux: relative to the install prefix, see linux.cmake)
if(NOT APPLE)
    set(SUNSHINE_ASSETS_DIR "${CMAKE_INSTALL_DATAROOTDIR}/playnowhost")
elseif(NOT SUNSHINE_ASSETS_DIR MATCHES "^${CMAKE_INSTALL_PREFIX}")
    set(SUNSHINE_ASSETS_DIR "${CMAKE_INSTALL_PREFIX}/${SUNSHINE_ASSETS_DIR}")
endif()
