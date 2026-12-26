cmake_minimum_required(VERSION 3.20.0)
project(btpacker VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(btpacker
	src/main.cpp
	src/AssetTypeInfo.hpp
	src/Manifest.hpp
	src/ManifestParser.hpp
	src/ManifestParser.cpp
	src/Packer.hpp
	src/Packer.cpp
	src/ManifestGenerator.hpp
	src/ManifestGenerator.cpp
	src/TypeMapping.hpp
	src/TypeMapping.cpp
)

target_set_metadata(btpacker
	NAME       "Blackthorn Asset Packer"
	VERSION    "${PROJECT_VERSION}"
	IDENTIFIER "com.blackthorn.tools.assetPacker"
	COMPANY    ""
	COPYRIGHT  ""
	TYPE       "application"
)
target_add_platform_resources(btpacker)

target_include_directories(btpacker
	PRIVATE
		src
		${BLACKTHORN_ROOT_DIR}/engine/include
		${BLACKTHORN_ROOT_DIR}/third_party/zstd/lib/common
)

target_link_libraries(btpacker
	PRIVATE
		BlackthornCLI
		libzstd_static
		nlohmann_json
)

target_compile_definitions(btpacker
	PRIVATE
		$<$<CONFIG:Debug>:BTPACKER_DEBUG>
)

target_compile_options(btpacker PRIVATE
	$<$<CXX_COMPILER_ID:MSVC>:
		/W4
		/permissive-
		/wd4100
		/wd4201

		$<$<CONFIG:Debug>:
			/Zi
			/GS
		>
		$<$<CONFIG:Release>:
			/O2
			/GL
		>
	>

	$<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:
		-Wall
		-Wextra
		-Wpedantic
		-Wshadow
		-Wno-unused-parameter

		$<$<CONFIG:Debug>:
			-Og
			-ggdb
		>
		$<$<CONFIG:Release>:
			-O2
		>
	>
)

set_target_properties(btpacker PROPERTIES
	OUTPUT_NAME              "btpacker"
	RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)

if(IPO_SUPPORTED)
	set_target_properties(btpacker PROPERTIES
		INTERPROCEDURAL_OPTIMIZATION $<$<CONFIG:Release>:TRUE>
	)
endif()