# razor3d editor: Dear ImGui (docking) + ImGuizmo + Material Design Icons +
# the user's own ImGuiConsole/PropertyGrid/FileDialog/FileExplorer/Splitter/
# Popup widgets, all vendored under vendor/ (see the plan for provenance —
# imgui-1.92.5, the full Lumos engine repo, and tmp/Editor/tmp respectively).
# Linked against `scene` the same way every demo/game target is.

find_package(SDL2 REQUIRED)
find_package(OpenGL REQUIRED)

add_executable(razor3d_editor
    src/main.cpp
    src/Editor.cpp
    src/ProjectSettings.cpp
    src/panels/ViewportPanel.cpp
    src/panels/HierarchyPanel.cpp
    src/panels/InspectorPanel.cpp
    src/panels/ConsolePanel.cpp
    src/panels/SettingsPanel.cpp

    vendor/imgui/imgui.cpp
    vendor/imgui/imgui_draw.cpp
    vendor/imgui/imgui_tables.cpp
    vendor/imgui/imgui_widgets.cpp
    vendor/imgui/imgui_demo.cpp
    vendor/imgui/imgui_stdlib.cpp
    vendor/imgui/backends/imgui_impl_sdl2.cpp
    vendor/imgui/backends/imgui_impl_opengl3.cpp
    vendor/imguizmo/ImGuizmo.cpp
    vendor/widgets/ImGuiConsole.cpp
)

target_include_directories(razor3d_editor PRIVATE
    src
    vendor/imgui
    vendor/imgui/backends
    vendor/imguizmo
    vendor/icons
    vendor/widgets
    ${CMAKE_SOURCE_DIR}/vendor/nlohmann # single-header JSON, used by ProjectSettings for project.json
)

target_link_libraries(razor3d_editor PRIVATE scene SDL2::SDL2 OpenGL::GL)

if(MSVC)
    target_compile_options(razor3d_editor PRIVATE /W3)
else()
    target_compile_options(razor3d_editor PRIVATE -Wno-unused-parameter)
endif()
