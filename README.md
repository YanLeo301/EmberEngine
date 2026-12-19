# Ember
# Ember

**Ember** is a small C++20 game-engine foundation built around Vulkan 1.3. It currently renders a colored 3D cube in a resizable GLFW window and provides the beginnings of a data-driven scene system.

The project is intentionally focused on a clear separation between the scene layer and the renderer. Scenes are loaded from YAML, converted into renderer-facing data, and then submitted to a private Vulkan implementation.

> **Status:** Early development. The built-in cube and vertex-color material are currently the only renderable assets.

## Features

- C++20 engine and game loop
- Vulkan 1.3 rendering with dynamic rendering, Synchronization 2, depth testing, and Vulkan Memory Allocator
- GLFW windowing and input
- Perspective camera with orbit and zoom controls
- EnTT-backed scene and entity management
- YAML scene loading with validation
- Parent-child hierarchies and transform propagation
- Blinn-Phong lighting with one directional light and up to eight point lights
- Slang shaders compiled to SPIR-V during the build
- GPU-independent scene extraction tests
- CMake dependency fetching for GLFW, GLM, VMA, EnTT, and yaml-cpp

## Project structure

```text
.
??? Assets/
?   ??? Scenes/             Example YAML scenes
?   ??? Shaders/            Slang shader source files
??? Engine/
?   ??? Core/               Engine lifecycle and main loop
?   ??? Platform/           GLFW window and events
?   ??? RenderData/         Shared mesh and material handles
?   ??? Renderer/           Camera, render data, and Vulkan renderer
?   ??? Scene/              Entities, transforms, extraction, and YAML loading
??? Game/                   Application entry point
??? tests/                  GPU-independent tests
??? CMakeLists.txt
??? README.md
```

The main CMake targets are:

| Target | Purpose |
| --- | --- |
| `ember_platform` | Window creation and platform events |
| `ember_renderer` | Vulkan renderer and frame submission |
| `ember_scene` | Scene data, hierarchy, and serialization |
| `ember_engine` | Engine lifecycle and main loop |
| `Ember` | Example application |
| `ember_render_scene_tests` | Scene and extraction tests |

## Requirements

The documented setup targets Windows, Visual Studio, and x64 Vulkan.

- Visual Studio with the **Desktop development with C++** workload
- Windows SDK
- CMake 3.24 or newer
- Git
- Vulkan SDK 1.3 or newer, including the Vulkan loader, headers, Khronos validation layers, and `slangc`
- A Vulkan 1.3-capable GPU and driver supporting dynamic rendering and Synchronization 2

Dependencies are fetched automatically by CMake when compatible installed packages are not found. The first configure therefore requires internet access.

## Build and run

From the repository root, open PowerShell and run:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
.\build\Debug\Ember.exe
```

For an optimized build:

```powershell
cmake --build build --config Release
.\build\Release\Ember.exe
```

`slangc` must be available on `PATH` or under `$env:VULKAN_SDK\Bin`. If it is installed elsewhere, provide its path during configuration:

```powershell
cmake -S . -B build -A x64 `
  -DSLANGC_EXECUTABLE="C:/path/to/slangc.exe"
```

Shaders are compiled to SPIR-V automatically. The default content root is the repository's `Assets` directory. To use a different content root:

```powershell
cmake -S . -B build -A x64 `
  -DEMBER_ASSET_ROOT="C:/path/to/Assets"
```

## Visual Studio

Open `Ember.slnx`, select the x64 Debug or Release configuration, and press **F5**. The solution project delegates its builds to CMake and uses the `Ember` target as the startup project.

Alternatively, open the repository as a CMake project or open the generated solution from the command-line build directory.

## Controls

- **Left mouse button + drag:** Orbit the camera around the scene origin
- **Mouse wheel:** Zoom in or out
- **Close the window:** Exit the application

Camera input changes the runtime view only; it does not modify the loaded scene.

## Scene files

The example application loads `Assets/Scenes/example.yaml`. Scene files use schema version 1:

```yaml
schema_version: 1
name: Example Scene
entities:
  - id: "9f4b2a1c-6d3e-4a80-9b71-2e5c8f0a1d34"
    name: Cube
    transform:
      position: [0.0, 0.0, 0.0]
      rotation_degrees_xyz: [0.0, 0.0, 0.0]
      scale: [1.0, 1.0, 1.0]
    components:
      mesh_renderer:
        mesh: builtin:cube
        material: builtin:vertex-color
      camera:
        primary: true
        vertical_field_of_view_degrees: 45.0
        near_plane: 0.1
        far_plane: 100.0
```

The loader validates UUIDs, parent references, hierarchy cycles, transforms, camera values, light values, supported assets, and scene boundaries. Every scene must contain exactly one primary camera. Parent-child relationships use entity UUIDs, and destroying an entity also destroys its descendants.

See `Assets/Scenes/example.yaml` for the complete example and available component fields.

## Rendering architecture

The scene system owns entities, components, hierarchy, and YAML serialization. Before rendering, it extracts a `RenderScene` containing camera, object, and light data. The renderer consumes this extracted data without depending on EnTT or exposing Vulkan handles to the rest of the engine.

The renderer currently uses fixed Blinn-Phong parameters and supports the built-in cube mesh with vertex colors as diffuse albedo. Swapchain resources are recreated after resize or an out-of-date presentation result, and partially initialized Vulkan resources are cleaned up on failure.

## Current limitations

The following systems are planned but not implemented:

- General asset and model loading
- Additional meshes and materials
- Scripting execution
- ImGui integration
- Physics
- Audio
- YAML serialization and scene editing

## Development notes

Debug builds enable Vulkan validation-layer diagnostics and write warnings and errors to `stderr`. For additional synchronization diagnostics in PowerShell:

```powershell
$env:VK_LAYER_ENABLES = 'VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT'
.\build\Debug\Ember.exe
```

If startup reports a missing validation layer, install or repair the Vulkan SDK and ensure its layers are discoverable in the current environment.
