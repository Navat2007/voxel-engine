cmake_minimum_required(VERSION 3.21)
project(VoxelPlanet LANGUAGES CXX)
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Use Visual Studio x64 with the Windows SDK")
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/W4 /utf-8 /permissive- /fp:precise /EHsc)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

add_library(planet STATIC src/World.cpp src/Fine.cpp src/Packing.cpp src/Climate.cpp src/Terrain.cpp src/Plants.cpp src/Camera.cpp
    src/Physics.cpp src/Destruction.cpp src/Water.cpp src/Grass.cpp)
target_include_directories(planet PUBLIC src)
add_executable(VoxelPlanet WIN32 src/Main.cpp src/Renderer.cpp src/Capture.cpp src/PhysicsCheck.cpp)
target_link_libraries(VoxelPlanet PRIVATE planet d3d11 dxgi d3dcompiler windowscodecs ole32 shell32)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT VoxelPlanet)
# The shader is a build input, also when only HLSL changes.
add_custom_target(planet_shader
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:VoxelPlanet>"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Planet.hlsl" "$<TARGET_FILE_DIR:VoxelPlanet>/Planet.hlsl"
  VERBATIM)
add_dependencies(VoxelPlanet planet_shader)
install(TARGETS VoxelPlanet RUNTIME DESTINATION .)
install(FILES shaders/Planet.hlsl DESTINATION .)

include(CTest)
if(BUILD_TESTING)
  add_executable(PlanetTests tests/PlanetTests.cpp)
  target_link_libraries(PlanetTests PRIVATE planet)
  add_test(NAME planet-core COMMAND PlanetTests)
  add_executable(PhysicsTests tests/PhysicsTests.cpp)
  target_link_libraries(PhysicsTests PRIVATE planet)
  add_test(NAME planet-physics COMMAND PhysicsTests)
endif()
