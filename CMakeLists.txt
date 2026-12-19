cmake_minimum_required(VERSION 3.25)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
	message(FATAL_ERROR "Use an out-of-source build, for example cmake --preset linux-gcc-debug.")
endif()

project(ProjectMosaic VERSION 0.1.0 LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	message(FATAL_ERROR "Project Mosaic requires Linux and GNU C++ (g++).")
endif()

include(CTest)

option(MOSAIC_BUILD_APP "Build the GLFW application" ON)
option(MOSAIC_ENABLE_GPU_TESTS "Register tests that open a window and use Vulkan validation" OFF)

find_package(Vulkan 1.4.357 REQUIRED COMPONENTS glslc)
if(NOT EXISTS "${Vulkan_INCLUDE_DIR}/vulkan/vulkan.hpp")
	message(FATAL_ERROR "Vulkan-Hpp (vulkan/vulkan.hpp) is missing. Install Vulkan headers with Vulkan-Hpp.")
endif()
find_program(MOSAIC_SPIRV_VAL NAMES spirv-val REQUIRED DOC "SPIRV-Tools validator")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export the compilation database")

add_library(mosaic_options INTERFACE)
target_compile_features(mosaic_options INTERFACE cxx_std_20)
target_compile_options(mosaic_options INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion)
target_link_options(mosaic_options INTERFACE -fuse-ld=bfd)

set(shaderOutput "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(shaderHeaders)
foreach(stage IN ITEMS Vert Frag)
	string(TOLOWER "${stage}" extension)
	set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Triangle.${extension}")
	set(spirv "${shaderOutput}/Triangle.${extension}.spv")
	set(header "${shaderOutput}/Triangle${stage}.h")
	set(depfile "${spirv}.d")
	add_custom_command(
		OUTPUT "${spirv}" "${header}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${shaderOutput}"
		COMMAND Vulkan::glslc --target-env=vulkan1.0 -MD -MF "${depfile}" "${source}" -o "${spirv}"
		COMMAND "${MOSAIC_SPIRV_VAL}" --target-env vulkan1.0 "${spirv}"
		COMMAND "${CMAKE_COMMAND}" "-DINPUT=${spirv}" "-DOUTPUT=${header}"
			"-DNAME=triangle${stage}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake"
		DEPENDS "${source}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpirv.cmake" Vulkan::glslc "${MOSAIC_SPIRV_VAL}"
		DEPFILE "${depfile}"
		VERBATIM
		COMMENT "Compiling, validating and embedding Triangle.${extension}"
	)
	list(APPEND shaderHeaders "${header}")
	if(BUILD_TESTING)
		add_test(NAME shader.${extension} COMMAND "${MOSAIC_SPIRV_VAL}" --target-env vulkan1.0 "${spirv}")
	endif()
endforeach()
add_custom_target(mosaic_shaders DEPENDS ${shaderHeaders})

add_library(mosaic_vulkan STATIC
	src/vulkan/VulkanContext.cpp
	src/vulkan/buffer.cpp
	src/vulkan/BufferTransfer.cpp
	src/vulkan/memory.cpp
	src/vulkan/Pipeline.cpp
	src/vulkan/Swapchain.cpp
	${shaderHeaders}
)
target_link_libraries(mosaic_vulkan PUBLIC mosaic_options Vulkan::Vulkan)
target_include_directories(mosaic_vulkan PUBLIC src PRIVATE "${shaderOutput}")
target_compile_definitions(mosaic_vulkan PUBLIC
	VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1
	VULKAN_HPP_NO_DEFAULT_DISPATCHER=1
	VULKAN_HPP_NO_SMART_HANDLE=1
)
add_dependencies(mosaic_vulkan mosaic_shaders)

if(MOSAIC_BUILD_APP)
	find_package(glfw3 3.4 REQUIRED CONFIG)

	add_library(mosaic_window STATIC src/Window.cpp)
	target_link_libraries(mosaic_window PUBLIC mosaic_vulkan PRIVATE glfw)
	target_compile_definitions(mosaic_window PRIVATE GLFW_INCLUDE_NONE)

	add_executable(Project-Mosaic src/Main.cpp src/Application.cpp)
	target_link_libraries(Project-Mosaic PRIVATE mosaic_window)
	target_compile_definitions(Project-Mosaic PRIVATE
		MOSAIC_DEFAULT_VALIDATION=$<IF:$<CONFIG:Debug>,1,0>
	)
endif()

if(BUILD_TESTING)
	add_executable(mosaic_ownership_tests tests/Ownership.cpp)
	target_link_libraries(mosaic_ownership_tests PRIVATE mosaic_options)
	target_include_directories(mosaic_ownership_tests PRIVATE src)
	add_test(NAME ownership COMMAND mosaic_ownership_tests)

	add_executable(mosaic_memory_tests tests/Memory.cpp)
	target_link_libraries(mosaic_memory_tests PRIVATE mosaic_vulkan)
	add_test(NAME memory COMMAND mosaic_memory_tests)

	add_executable(mosaic_buffer_tests tests/Buffer.cpp)
	target_link_libraries(mosaic_buffer_tests PRIVATE mosaic_vulkan)
	add_test(NAME buffer COMMAND mosaic_buffer_tests)

	if(MOSAIC_ENABLE_GPU_TESTS)
		if(NOT MOSAIC_BUILD_APP)
			message(FATAL_ERROR "MOSAIC_ENABLE_GPU_TESTS requires MOSAIC_BUILD_APP.")
		endif()
		add_executable(mosaic_gpu_tests tests/Gpu.cpp)
		target_link_libraries(mosaic_gpu_tests PRIVATE mosaic_window glfw)
		add_test(NAME gpu.startup_shutdown COMMAND mosaic_gpu_tests)
		add_test(NAME gpu.resize COMMAND mosaic_gpu_tests resize)
		add_test(NAME gpu.minimize_restore COMMAND mosaic_gpu_tests minimize)
		add_test(NAME gpu.memory COMMAND mosaic_gpu_tests memory)
		set_tests_properties(gpu.startup_shutdown gpu.resize gpu.minimize_restore gpu.memory
			PROPERTIES LABELS gpu RUN_SERIAL TRUE TIMEOUT 40 SKIP_RETURN_CODE 77)
	endif()
endif()
