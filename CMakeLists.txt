cmake_minimum_required(VERSION 3.16)
project(katool VERSION 1.0.0 LANGUAGES CXX)
 
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
 
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
 
# Windows 上想保留控制台看日志：cmake -DKATOOL_CONSOLE=ON
option(KATOOL_CONSOLE "Keep console window on Windows (for debugging)" OFF)
 
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Sql)
 
add_executable(katool
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
    src/Store.cpp
    src/Store.h
    src/ApiSettingsDialog.cpp
    src/ApiSettingsDialog.h
    src/WorkspaceDialog.cpp
    src/WorkspaceDialog.h
    src/AiClient.cpp
    src/AiClient.h
    src/ToolRunner.cpp
    src/ToolRunner.h
    src/ToolApprovalDialog.cpp
    src/ToolApprovalDialog.h
    src/CompressDialog.cpp
    src/CompressDialog.h
    src/ChatInput.cpp
    src/ChatInput.h
    src/ChatView.cpp
    src/ChatView.h
    src/ChatRenderer.cpp
    src/ChatRenderer.h
    src/Crypto.cpp
    src/Crypto.h
    src/Platform.h
)
 
target_link_libraries(katool PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::Sql
)
 
# ---------- 加密后端：OpenSSL 优先，Windows 上退回系统 BCrypt ----------
find_package(OpenSSL QUIET)
if(OpenSSL_FOUND)
    target_link_libraries(katool PRIVATE OpenSSL::Crypto)
    target_compile_definitions(katool PRIVATE KATOOL_USE_OPENSSL)
    message(STATUS "katool: 加密后端 = OpenSSL AES-256-GCM")
elseif(WIN32)
    target_link_libraries(katool PRIVATE bcrypt)
    message(STATUS "katool: 未找到 OpenSSL，加密后端 = Windows BCrypt AES-256-GCM")
else()
    message(WARNING "katool: 未找到 OpenSSL，API key 将无法加密（降级明文）")
endif()
 
if(MSVC)
    target_compile_options(katool PRIVATE /W3 /utf-8 /permissive-)
else()
    target_compile_options(katool PRIVATE -Wall -Wextra)
endif()
 
if(WIN32 AND NOT KATOOL_CONSOLE)
    set_target_properties(katool PROPERTIES WIN32_EXECUTABLE ON)
endif()
