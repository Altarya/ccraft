#Initial setup
cmake_minimum_required(VERSION 3.31.6)

project(ccraft VERSION 0.0.1 LANGUAGES C CXX)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

#Find all source and header files automatically
file(GLOB ccraft_client_headers ${CMAKE_SOURCE_DIR}/src-client/*.h)
file(GLOB ccraft_client_headerscpp ${CMAKE_SOURCE_DIR}/src-client/*.hpp)
file(GLOB ccraft_client_sources ${CMAKE_SOURCE_DIR}/src-client/*.c)
file(GLOB ccraft_client_sourcescpp ${CMAKE_SOURCE_DIR}/src-client/*.cpp)
set_source_files_properties(${ccraft_client_sources} PROPERTIES LANGUAGE C )
set_source_files_properties(${ccraft_client_sourcescpp} PROPERTIES LANGUAGE CXX )

#Setup targets
add_executable(ccraft ${ccraft_client_sources} ${ccraft_client_sourcescpp} ${ccraft_client_headers} ${ccraft_client_headerspp})
target_include_directories(ccraft PRIVATE ${CMAKE_SOURCE_DIR}/src-client)
target_sources(ccraft PRIVATE ${ccraft_client_sources} ${ccraft_client_sourcescpp})
include_directories(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game)
include_directories(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game/lib)
set_target_properties(ccraft PROPERTIES 
	ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/game/lib"
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/game/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/game/"
)

add_definitions("-fdeclspec")
target_link_options(ccraft PRIVATE -Wl,--export-dynamic)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set_target_properties(ccraft PROPERTIES ENABLE_EXPORTS ON C_VISIBILITY_PRESET default CXX_VISIBILITY_PRESET default VISIBILITY_INLINES_HIDDEN OFF)
target_compile_options(ccraft PRIVATE -fvisibility=default)
target_link_options(ccraft PRIVATE -Wl,--export-dynamic)

#Enforce C 23
set_property(TARGET ccraft PROPERTY C_STANDARD 23)
set_property(TARGET ccraft PROPERTY C_STANDARD_REQUIRED ON)
set_property(TARGET ccraft PROPERTY CXX_STANDARD 23)
set_property(TARGET ccraft PROPERTY CXX_STANDARD_REQUIRED ON)

#Enforce C++ 23
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
add_compile_options(-pthread)
add_link_options(-pthread)

target_compile_options(ccraft PRIVATE -pthread)
target_link_options(ccraft PRIVATE -pthread)

#SDL3
add_subdirectory(${CMAKE_SOURCE_DIR}/deps/SDL)
include_directories(${CMAKE_SOURCE_DIR}/deps/SDL/include)
target_link_libraries(ccraft PRIVATE SDL3::SDL3)
target_compile_definitions(ccraft PRIVATE RMLUI_SDL_VERSION_MAJOR=3)

#SDL Image
set(SDLIMAGE_JXL ON CACHE BOOL "" FORCE)
set(SDLIMAGE_JXL_SHARED OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_SOURCE_DIR}/deps/SDL_image)
include_directories(${CMAKE_SOURCE_DIR}/deps/SDL_image/include)
target_link_libraries(ccraft PRIVATE SDL3_image::SDL3_image)

#Standard C++ library
target_link_libraries(ccraft PRIVATE stdc++)

#LibM
target_link_libraries(ccraft PRIVATE m)

#BGFX
set(BGFX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/bgfx")
include_directories("${BGFX_DIR}/deps/bgfx/c99")
set(BX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/bx")
include_directories("${BX_DIR}/include")
set(BIMG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/bimg")
include_directories("${BIMG_DIR}/include")
set(SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/shaders")
include_directories("${BGFX_DIR}/3rdparty/")
include_directories("${BGFX_DIR}/include")
add_custom_command(
	COMMAND make linux-clang
	WORKING_DIRECTORY ${BGFX_DIR}
	COMMENT "Building BGFX, BX & BIMG"
	OUTPUT ${BGFX_DIR}/.build/libbgfxDebug.a
	USES_TERMINAL
)
add_custom_target(bgfx DEPENDS ${BGFX_DIR}/.build/libbgfxDebug.a)
add_dependencies(ccraft bgfx)

file(GLOB BGFXITLibs ${BGFX_DIR}/.build/*.a)

foreach(BGFXITLib ${BGFXITLibs})
	add_custom_command(TARGET ccraft PRE_LINK
					COMMAND ${CMAKE_COMMAND} -E
						copy ${BGFXITLib} ${CMAKE_SOURCE_DIR}/build)
endforeach()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	#set(BUILDWITHBGFXDEBUG ON)
endif(CMAKE_BUILD_TYPE STREQUAL "Debug")

if(BUILDWITHBGFXDEBUG)
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbgfxDebug.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbxDebug.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbimg_encodeDebug.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbimg_decodeDebug.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbimgDebug.a")
else()
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbgfxRelease.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbxRelease.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbimg_encodeRelease.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbimg_decodeRelease.a")
	target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libbimgRelease.a")
endif(BUILDWITHBGFXDEBUG)

#Copy bgfx shader helpers
add_custom_command(TARGET ccraft PRE_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
    "${PROJECT_SOURCE_DIR}/deps/bgfx/src/bgfx_shader.sh" 
    ${CMAKE_SOURCE_DIR}/resources/shaders
) 
add_custom_command(TARGET ccraft PRE_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
    "${PROJECT_SOURCE_DIR}/deps/bgfx/examples/common/shaderlib.sh" 
    ${CMAKE_SOURCE_DIR}/resources/shaders
) 

message("Compiling BGFX Shaders...")
message("Compiling RmlUI Shaders...")
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type vertex --depends -f vs_rmlui.glsl -o ./gl/vs_rmlui.bin --varyingdef ./varying.def.sc -i ./ -p 440 --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi VERTEX GL"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type vertex --depends -f vs_rmlui.glsl -o ./vulkan/vs_rmlui.bin --varyingdef ./varying.def.sc -i ./ -p spirv --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi VERTEX Vulkan"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type fragment --depends -f fs_rmlui.glsl -o ./gl/fs_rmlui.bin --varyingdef ./varying.def.sc -i ./ -p 440 --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi FRAGMENT GL"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type fragment --depends -f fs_rmlui.glsl -o ./vulkan/fs_rmlui.bin --varyingdef ./varying.def.sc -i ./ -p spirv --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi FRAGMENT Vulkan"
)
message("Compiling 3D Shaders...")
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type vertex --depends -f vs_3d.glsl -o ./gl/vs_3d.bin --varyingdef ./varying.def.sc -i ./ -p 440 --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi VERTEX GL"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type vertex --depends -f vs_3d.glsl -o ./vulkan/vs_3d.bin --varyingdef ./varying.def.sc -i ./ -p spirv --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi VERTEX Vulkan"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type fragment --depends -f fs_3d.glsl -o ./gl/fs_3d.bin --varyingdef ./varying.def.sc -i ./ -p 440 --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi FRAGMENT GL"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type fragment --depends -f fs_3d.glsl -o ./vulkan/fs_3d.bin --varyingdef ./varying.def.sc -i ./ -p spirv --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
	COMMENT "Compiling RmlUi FRAGMENT Vulkan"
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type vertex --depends -f vs_crackfill.glsl -o ./gl/vs_crackfill.bin --varyingdef ./varying.def.sc -i ./ -p 440 --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type vertex --depends -f vs_crackfill.glsl -o ./vulkan/vs_crackfill.bin --varyingdef ./varying.def.sc -i ./ -p spirv --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type fragment --depends -f fs_crackfill.glsl -o ./gl/fs_crackfill.bin --varyingdef ./varying.def.sc -i ./ -p 440 --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
)
add_custom_command(TARGET ccraft POST_BUILD
	COMMAND ../../deps/bgfx/.build/linux64_clang/bin/shadercDebug --type fragment --depends -f fs_crackfill.glsl -o ./vulkan/fs_crackfill.bin --varyingdef ./varying.def.sc -i ./ -p spirv --platform linux
	WORKING_DIRECTORY ${SHADER_DIR}
)

#Copy extra resources, ie: lua scripts, textures, sounds, etc... to the out folder
add_custom_command(TARGET ccraft POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${PROJECT_SOURCE_DIR}/resources" 
    ${CMAKE_SOURCE_DIR}/deps/bgfx/.build/linux64_clang/bin/game/resources
) 

#LuaJIT
set(LUAJIT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/LuaJIT/src")
include_directories("${LUAJIT_DIR}")
add_custom_command(
	COMMAND make
	WORKING_DIRECTORY ${LUAJIT_DIR}
	COMMENT "Building LuaJIT"
	OUTPUT ${LUAJIT_DIR}/libluajit.a
	USES_TERMINAL
)
add_custom_target(luajit DEPENDS ${LUAJIT_DIR}/libluajit.a)
add_dependencies(ccraft luajit)

file(GLOB LUAJITLibs ${CMAKE_CURRENT_SOURCE_DIR}/deps/LuaJIT/src/*.a)

foreach(LUAJITLib ${LUAJITLibs})
	add_custom_command(TARGET ccraft PRE_LINK
					COMMAND ${CMAKE_COMMAND} -E
						copy ${LUAJITLib} ${CMAKE_SOURCE_DIR}/build)
endforeach()

target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libluajit.a")

#LunaSVG
add_subdirectory(${CMAKE_SOURCE_DIR}/deps/lunasvg)

#rLottie
add_subdirectory(${CMAKE_SOURCE_DIR}/deps/rlottie)

#RmlUi
set(RMLUI_BACKEND "native" CACHE STRING "" FORCE)
set(RMLUI_FONT_ENGINE_ENABLED ON CACHE BOOL "" FORCE)
#set(RMLUI_LOTTIE_PLUGIN ON CACHE BOOL "" FORCE) TODO: FIX THIS BREAKING FUNCTION EXPORTS
set(RMLUI_SVG_PLUGIN ON CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS ON CACHE BOOL "" FORCE)
set(RML_LUA_BINDINGS_LIBRARY "luajit" CACHE STRING "" FORCE)
set(LUA_LIBRARIES "${CMAKE_BINARY_DIR}/libluajit.a" CACHE STRING "" FORCE)
set(LUA_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/LuaJIT/src" CACHE STRING "" FORCE)
add_subdirectory(${CMAKE_SOURCE_DIR}/deps/RmlUi)
include_directories(${CMAKE_SOURCE_DIR}/deps/RmlUi/Include)
include_directories(${CMAKE_SOURCE_DIR}/deps/RmlUi/Backends)
add_compile_definitions(RMLUI_SDL_VERSION_MAJOR=3)
add_library(rmlui_sdl "${CMAKE_SOURCE_DIR}/deps/RmlUi/Backends/RmlUi_Platform_SDL.cpp" "${CMAKE_SOURCE_DIR}/deps/RmlUi/Backends/RmlUi_Platform_SDL.h")
target_link_libraries(rmlui_sdl PRIVATE SDL3::SDL3)
target_link_libraries(ccraft PRIVATE rmlui rmlui_lua rmlui_sdl)

#LuaCompat
set(LUACOMPAT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/lua-compat-5.3")
include_directories("${LUACOMPAT_DIR}")
file(GLOB luacompat_headers ${LUACOMPAT_DIR}/*.h)
file(GLOB luacompat_sources ${LUACOMPAT_DIR}/*.c)
add_library(luacompat "${LUACOMPAT_DIR}/c-api/compat-5.3.c" "${LUACOMPAT_DIR}/c-api/compat-5.3.h" ${luacompat_sources} ${luacompat_headers})
target_link_libraries(ccraft PRIVATE luacompat)
file(GLOB luacompatscripts ${LUACOMPAT_DIR}/compat53/*.lua)
foreach(luacompatscript ${luacompatscripts})
	add_custom_command(TARGET ccraft PRE_LINK
					COMMAND ${CMAKE_COMMAND} -E
						copy ${luacompatscript} ${CMAKE_SOURCE_DIR}/resources/scripts/compat53)
endforeach()

#CGLM
set(CGLM_USE_C99 OFF CACHE BOOL "" FORCE)
set(CGLM_STATIC ON CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/deps/cglm/)
target_link_libraries(ccraft PRIVATE cglm)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/deps/cglm/include)

#xxHash
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/deps/xxHash/")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	add_compile_definitions(XXH_DEBUGLEVEL=1)
endif(CMAKE_BUILD_TYPE STREQUAL "Debug")
add_library(xxhash ${CMAKE_CURRENT_SOURCE_DIR}/deps/xxHash/xxhash.c ${CMAKE_CURRENT_SOURCE_DIR}/deps/xxHash/xxhash.h)
target_link_libraries(ccraft PRIVATE xxhash)

#uuid4
include_directories("${CMAKE_CURRENT_SOURCE_DIR}/deps/uuid4/src")
add_library(uuid4 ${CMAKE_CURRENT_SOURCE_DIR}/deps/uuid4/src/uuid4.c ${CMAKE_CURRENT_SOURCE_DIR}/deps/uuid4/src/uuid4.h)
target_link_libraries(ccraft PRIVATE uuid4)

#STC
set(STC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/STC")
include_directories("${STC_DIR}/include")
add_custom_command(
	COMMAND make CC=clang
	WORKING_DIRECTORY ${STC_DIR}
	COMMENT "Building STC"
	OUTPUT ${STC_DIR}/build/Linux_clang/libstc.a
	USES_TERMINAL
)
add_custom_target(stclib DEPENDS ${STC_DIR}/build/Linux_clang/libstc.a)
add_dependencies(ccraft stclib)
file(GLOB stclibs ${STC_DIR}/build/Linux_clang/*.a)
foreach(stclib ${stclibs})
	add_custom_command(TARGET ccraft PRE_LINK
					COMMAND ${CMAKE_COMMAND} -E
						copy ${stclib} ${CMAKE_SOURCE_DIR}/build)
endforeach()
target_link_libraries(ccraft PRIVATE "${CMAKE_BINARY_DIR}/libstc.a")

#RenderDoc
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	target_link_libraries(ccraft PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/resources/libs/librenderdoc.so")
endif(CMAKE_BUILD_TYPE STREQUAL "Debug")

#OpenAL-soft
set(SDL3_FOUND TRUE CACHE BOOL "" FORCE)
set(ALSOFT_REQUIRE_SDL3 OFF CACHE BOOL "" FORCE)
set(ALSOFT_BACKEND_SDL3 ON CACHE BOOL "" FORCE)
set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_ENABLE_MODULES OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/deps/openal-soft/)
target_link_libraries(ccraft PRIVATE OpenAL::OpenAL)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/deps/openal-soft/include)

#stb
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/deps/stb)

#box3d
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/deps/box3d/)
target_link_libraries(ccraft PRIVATE box3d::box3d)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/deps/box3d/include)

#FastNoise2
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/deps/FastNoise2/)
target_link_libraries(ccraft PRIVATE FastNoise2)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/deps/FastNoise2/include)

#tomlc17
set(TOMLC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/tomlc17")
add_library(tomlc17 ${TOMLC_DIR}/src/tomlc17.h ${TOMLC_DIR}/src/tomlcpp.hpp ${TOMLC_DIR}/src/tomlc17.c)
target_link_libraries(ccraft PRIVATE tomlc17)
include_directories(${TOMLC_DIR}/src)