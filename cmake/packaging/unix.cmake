# unix specific packaging
# put anything here that applies to both linux and macos

# return here if building a macos package
if(SUNSHINE_PACKAGE_MACOS)
    return()
endif()

install(TARGETS sunshine RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
