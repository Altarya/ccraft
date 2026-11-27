#Initial setup
cmake_minimum_required(VERSION 3.30)

project(ccraft VERSION 0.0.1 LANGUAGES C CXX)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

#Find all source and header files automatically
file(GLOB ccraft_client_headers ${CMAKE_SOURCE_DIR}/src-client/*.h)
file(GLOB ccraft_client_sources ${CMAKE_SOURCE_DIR}/src-client/*.c)
set_source_files_properties(${ccraft_client_sources} PROPERTIES LANGUAGE C )

#Setup targets
add_executable(ccraft ${ccraft_client_sources} ${ccraft_client_headers})
target_include_directories(ccraft PRIVATE ${CMAKE_SOURCE_DIR}/src-client)
target_sources(ccraft PRIVATE ${ccraft_client_sources})
include_directories(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game)
include_directories(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game/lib)
set_target_properties(ccraft PROPERTIES 
	ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/game/lib"
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/game/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/game/"
)

#Enforce C 23
set_property(TARGET ccraft PROPERTY C_STANDARD 23)
set_property(TARGET ccraft PROPERTY C_STANDARD_REQUIRED ON)

#SDL3
add_subdirectory(${CMAKE_SOURCE_DIR}/deps/SDL)
include_directories(${CMAKE_SOURCE_DIR}/deps/SDL/include)
target_link_libraries(ccraft PRIVATE SDL3::SDL3)