cmake_minimum_required(VERSION 3.20)
project(Battleship LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(OUTPUT_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${OUTPUT_BIN_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG "${OUTPUT_BIN_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE "${OUTPUT_BIN_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${OUTPUT_BIN_DIR}")

if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
    add_compile_options(/W3 /EHsc /MP)
endif()

add_library(BattleshipCore STATIC
    Source/Battleship/Core/BattleshipBoard.cpp
    Source/Battleship/Core/BattleshipGameLogic.cpp
    Source/Battleship/Core/ProfileAndConfig.cpp
    Source/Battleship/Network/P2PProtocol.cpp
    Source/Battleship/Network/P2PPeerNode.cpp
)

target_include_directories(BattleshipCore PUBLIC
    Source/Battleship
    Source/Battleship/Core
    Source/Battleship/Network
)

if(WIN32)
    target_link_libraries(BattleshipCore PUBLIC ws2_32)
endif()

add_executable(BattleshipStandalone
    Source/Standalone/AudioSystem.cpp
    Source/Standalone/MeshLoader.cpp
    Source/Standalone/D3D11Renderer.cpp
    Source/Standalone/StandaloneMain.cpp
)

target_include_directories(BattleshipStandalone PRIVATE
    Source/Standalone
    Source/Battleship
    Source/Battleship/Core
    Source/Battleship/Network
)

if(WIN32)
    target_link_libraries(BattleshipStandalone PRIVATE
        BattleshipCore
        d3d11
        dxgi
        d3dcompiler
        winmm
        user32
        gdi32
    )
endif()

add_executable(BattleshipTests
    Source/Tests/MultiplayerP2PTests.cpp
)

target_include_directories(BattleshipTests PRIVATE
    Source/Battleship
    Source/Battleship/Core
    Source/Battleship/Network
)

target_link_libraries(BattleshipTests PRIVATE BattleshipCore)
