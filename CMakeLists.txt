cmake_minimum_required(VERSION 3.15)
project(viscillateApp CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Find WIL and unofficial-webview2 packages
find_package(wil CONFIG REQUIRED)
find_package(unofficial-webview2 CONFIG REQUIRED)

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/resources)

# Statically link the MSVC runtime (so users don't need to install VCRedist)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# add WIN32 to the add_executable command to prevent a console window from appearing when the application is run
add_executable(viscillateApp WIN32
    main.cpp
    frontendMsgHandler.cpp
    serialCommands.cpp
    rpDataProcessor.cpp
    resources/app.rc
)

# Link targets
target_link_libraries(viscillateApp PRIVATE
    WIL::WIL
    unofficial::webview2::webview2
)

# copy the 'UI' directory to the output folder after building
add_custom_command(TARGET viscillateApp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/UI
    $<TARGET_FILE_DIR:viscillateApp>/UI
)