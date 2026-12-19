cmake_minimum_required(VERSION 3.24)
project(Ember VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(EMBER_ASSET_ROOT "${PROJECT_SOURCE_DIR}/Assets" CACHE PATH "Root directory for game content")
get_filename_component(EMBER_ASSET_ROOT "${EMBER_ASSET_ROOT}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
if(NOT IS_DIRECTORY "${EMBER_ASSET_ROOT}")
	message(FATAL_ERROR "EMBER_ASSET_ROOT must name an existing directory: ${EMBER_ASSET_ROOT}")
endif()

find_package(Vulkan 1.3 REQUIRED)
find_package(glfw3 3.3 QUIET)
find_package(glm 1.0 QUIET)
find_package(VulkanMemoryAllocator 3.2 CONFIG QUIET)
if(NOT TARGET GPUOpen::VulkanMemoryAllocator)
	include(FetchContent)
	FetchContent_Declare(VulkanMemoryAllocator
		GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
		GIT_TAG v3.2.0
		GIT_SHALLOW TRUE)
	FetchContent_MakeAvailable(VulkanMemoryAllocator)
endif()
if(NOT TARGET glfw)
	include(FetchContent)
	set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
	FetchContent_Declare(glfw
		GIT_REPOSITORY https://github.com/glfw/glfw.git
		GIT_TAG 3.4
		GIT_SHALLOW TRUE)
	FetchContent_MakeAvailable(glfw)
endif()
if(NOT TARGET glm::glm)
	include(FetchContent)
	FetchContent_Declare(glm
		GIT_REPOSITORY https://github.com/g-truc/glm.git
		GIT_TAG 1.0.1
		GIT_SHALLOW TRUE)
	FetchContent_MakeAvailable(glm)
endif()
find_package(EnTT 3.15 CONFIG QUIET)
if(NOT TARGET EnTT::EnTT)
	include(FetchContent)
	FetchContent_Declare(entt
		GIT_REPOSITORY https://github.com/skypjack/entt.git
		GIT_TAG v3.15.0
		GIT_SHALLOW TRUE)
	FetchContent_MakeAvailable(entt)
endif()
find_package(yaml-cpp 0.8 CONFIG QUIET)
if(NOT TARGET yaml-cpp::yaml-cpp)
	include(FetchContent)
	FetchContent_Declare(yaml-cpp
		GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
		GIT_TAG 0.8.0
		GIT_SHALLOW TRUE)
	set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
	FetchContent_MakeAvailable(yaml-cpp)
endif()

find_program(SLANGC_EXECUTABLE NAMES slangc HINTS "$ENV{VULKAN_SDK}/Bin")
if(NOT SLANGC_EXECUTABLE OR NOT EXISTS "${SLANGC_EXECUTABLE}")
	message(FATAL_ERROR "slangc was not found. Install Slang or the Vulkan SDK, or set SLANGC_EXECUTABLE to a valid compiler path.")
endif()
set(EMBER_SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(EMBER_VERTEX_SHADER "${PROJECT_SOURCE_DIR}/Assets/Shaders/cube.vert.slang")
set(EMBER_FRAGMENT_SHADER "${PROJECT_SOURCE_DIR}/Assets/Shaders/cube.frag.slang")
set(EMBER_VERTEX_SPIRV "${EMBER_SHADER_OUTPUT_DIR}/cube.vert.spv")
set(EMBER_FRAGMENT_SPIRV "${EMBER_SHADER_OUTPUT_DIR}/cube.frag.spv")
add_custom_command(OUTPUT "${EMBER_VERTEX_SPIRV}"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${EMBER_SHADER_OUTPUT_DIR}"
	COMMAND "${SLANGC_EXECUTABLE}" -target spirv -profile spirv_1_6 -stage vertex -entry vertexMain
		-matrix-layout-column-major "${EMBER_VERTEX_SHADER}" -o "${EMBER_VERTEX_SPIRV}"
	DEPENDS "${EMBER_VERTEX_SHADER}"
	VERBATIM)
add_custom_command(OUTPUT "${EMBER_FRAGMENT_SPIRV}"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${EMBER_SHADER_OUTPUT_DIR}"
	COMMAND "${SLANGC_EXECUTABLE}" -target spirv -profile spirv_1_6 -stage fragment -entry fragmentMain
		"${EMBER_FRAGMENT_SHADER}" -o "${EMBER_FRAGMENT_SPIRV}"
	DEPENDS "${EMBER_FRAGMENT_SHADER}"
	VERBATIM)
add_custom_target(ember_shaders DEPENDS "${EMBER_VERTEX_SPIRV}" "${EMBER_FRAGMENT_SPIRV}")

include(CTest)

add_library(ember_platform Engine/Platform/Window.cpp Engine/Platform/Window.h)
target_include_directories(ember_platform PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(ember_platform PUBLIC glfw)

add_library(ember_renderer Engine/Renderer/Renderer.cpp Engine/Renderer/Renderer.h Engine/Renderer/Camera.h Engine/Renderer/RenderScene.h Engine/RenderData/RenderHandles.h)
target_include_directories(ember_renderer PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(ember_renderer PUBLIC ember_platform glm::glm PRIVATE Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator)
target_compile_definitions(ember_renderer PRIVATE EMBER_SHADER_DIR="${EMBER_SHADER_OUTPUT_DIR}")
add_dependencies(ember_renderer ember_shaders)

add_library(ember_scene
	Engine/Scene/Scene.cpp
	Engine/Scene/Scene.h
	Engine/RenderData/RenderHandles.h
	Engine/Scene/RenderSceneExtractor.cpp
	Engine/Scene/RenderSceneExtractor.h
	Engine/Scene/SceneSerializer.cpp
	Engine/Scene/SceneSerializer.h)
target_include_directories(ember_scene PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(ember_scene PUBLIC EnTT::EnTT glm::glm PRIVATE yaml-cpp::yaml-cpp)
target_compile_definitions(ember_scene PRIVATE EMBER_ASSET_ROOT="${EMBER_ASSET_ROOT}")

add_library(ember_engine Engine/Core/Engine.cpp Engine/Core/Engine.h)
target_include_directories(ember_engine PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(ember_engine PUBLIC ember_renderer PRIVATE ember_platform)

add_executable(Ember Game/Main.cpp)
target_link_libraries(Ember PRIVATE ember_engine ember_scene)

if(BUILD_TESTING)
	add_executable(ember_render_scene_tests tests/RenderSceneTests.cpp)
	target_include_directories(ember_render_scene_tests PRIVATE ${PROJECT_SOURCE_DIR})
	target_link_libraries(ember_render_scene_tests PRIVATE ember_scene)
	add_test(NAME ember_render_scene COMMAND ember_render_scene_tests)
endif()

if(MSVC)
	foreach(target ember_platform ember_renderer ember_scene ember_engine Ember)
		target_compile_options(${target} PRIVATE /W4 /permissive-)
	endforeach()
	if(BUILD_TESTING)
		target_compile_options(ember_render_scene_tests PRIVATE /W4 /permissive-)
	endif()
	set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT Ember)
endif()
