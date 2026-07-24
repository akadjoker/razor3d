#pragma once

#include "../EditorPanel.hpp"
#include <scene/SceneSerializer.hpp>

class Node;

// Tree view over Scene::root()'s Node graph. Clicking a row sets
// Editor::set_selected() — the single source of truth InspectorPanel and
// ViewportPanel's gizmo both read from. Right-click gives a Delete context
// menu; drag a row onto another to reparent (or onto empty space to move it
// to the scene root) — both go through CommandStack, same as transform
// edits (see DeleteNodeCommand/ReparentNodeCommand in the .cpp).
class HierarchyPanel : public EditorPanel
{
public:
    explicit HierarchyPanel(Editor* editor) : EditorPanel("Hierarchy", editor) {}

    void OnImGui() override;

private:
    void DrawNode(Node* node); // recursive: one ImGui tree row per Node + its children
    void DrawCreateMenu(Node* parent); // "Create" submenu, shared by the per-node and empty-space context menus

    // Tree mutation (delete/reparent/create) can't happen mid-traversal — it
    // would invalidate the get_children() vector DrawNode's own recursion is
    // iterating. Rows just record intent here; OnImGui() applies it once,
    // after the whole tree has been drawn for the frame.
    Node* m_pendingDelete = nullptr;
    Node* m_pendingReparentNode = nullptr;
    Node* m_pendingReparentTarget = nullptr; // nullptr + m_pendingReparentToRoot = drop onto scene root
    bool m_pendingReparentToRoot = false;
    bool m_pendingReparentAsSibling = false; // Shift held on drop: become m_pendingReparentTarget's sibling (its parent's child) instead of its child — "move up a level"

    Node* m_pendingCreateParent = nullptr;
    int m_pendingCreatePrimitive = -1; // PrimitiveType cast to int; -1 = empty Node3D, -2 = camera, -3 = asset (see m_pendingCreateAssetName)
    std::string m_pendingCreateAssetName;

    Node* m_pendingMoveNode = nullptr;
    bool m_pendingMoveEarlier = true;

    Node* m_pendingDuplicate = nullptr;
};
