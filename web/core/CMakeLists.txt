cmake_minimum_required(VERSION 3.22)
project(VesperWebCore LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui)
set(src "${CMAKE_CURRENT_LIST_DIR}/../../desktop/src")
add_executable(vesper-core main.cpp
    ${src}/storage/NoteFile.cpp
    ${src}/backups/Backups.cpp ${src}/backups/SnapshotTree.cpp
    ${src}/history/Git.cpp ${src}/history/LocalHistory.cpp ${src}/images/Images.cpp
    ${src}/search/Search.cpp ${src}/search/Replace.cpp ${src}/search/Tags.cpp
    ${src}/workspace/Vault.cpp ${src}/workspace/Config.cpp)
target_include_directories(vesper-core PRIVATE ${src})
target_link_libraries(vesper-core PRIVATE Qt6::Core Qt6::Gui)
