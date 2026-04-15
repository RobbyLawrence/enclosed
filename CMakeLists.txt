cmake_minimum_required(VERSION 3.10)
project(enclosed)

# Set C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Set output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_OBJECT_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/obj)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Add cmake directory to module path
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

# Find Gurobi
# Update the GUROBI_HOME path if your installation is in a different location
# Or set it via environment variable: export GUROBI_HOME=/path/to/gurobi
set(GUROBI_HOME "/Library/gurobi1201/macos_universal2" CACHE PATH "Gurobi installation directory")

find_package(Gurobi REQUIRED)

# Find libcurl for fetching puzzles from enclose.horse
find_package(CURL REQUIRED)

# Collect all source files from src directory
file(GLOB SOURCES "src/*.cpp" "src/*.cc" "src/*.cxx")

# Create the executable
if(SOURCES)
    add_executable(enclosed ${SOURCES})

    # Link against Gurobi and libcurl
    target_link_libraries(enclosed PRIVATE
        ${GUROBI_LIBRARIES}
        CURL::libcurl
    )

    # Include Gurobi headers
    target_include_directories(enclosed PRIVATE
        ${GUROBI_INCLUDE_DIRS}
    )

    message(STATUS "Executable will be built to: ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    message(STATUS "Object files will be placed in: ${CMAKE_OBJECT_OUTPUT_DIRECTORY}")
    message(STATUS "Gurobi libraries linked: ${GUROBI_LIBRARIES}")
else()
    message(WARNING "No source files found in src directory")
endif()
