#include "HierarchyPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include <imgui.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/Node.hpp>

// Detach-without-destroy, undoable — Node::remove_child() already does
// exactly that (ownership of the subtree returns to the caller, see its own
// doc comment in Node.hpp), so Do()/Undo() here just toggle who currently
// owns `node`: the scene graph (attached) or this command (detached, about
// to be discarded). `detached` tracks which, so the destructor only ever
// deletes the node on the branch where nothing else still references it —
// if this command gets evicted from the stack (CommandStack::Execute()
// clearing the redo history, or CommandStack::Clear()) while `node` is
// still attached (i.e. after an Undo()), the scene graph owns it and must
// NOT be deleted here.
struct DeleteNodeCommand : EditorCommand
{
    Node* node = nullptr;
    Node* parent = nullptr;
    bool detached = false;

    void Do() override
    {
        parent->remove_child(node);
        detached = true;
    }
    void Undo() override
    {
        parent->add_child(node); // re-appends at the end of parent's children — original sibling index isn't preserved, harmless for a tree view
        detached = false;
    }
    ~DeleteNodeCommand() override
    {
        if (detached) delete node;
    }
};

// Node::add_child() already detaches from whatever parent the child
// currently has (see Node.cpp) — no explicit remove_child needed here.
struct ReparentNodeCommand : EditorCommand
{
    Node* node = nullptr;
    Node* oldParent = nullptr;
    Node* newParent = nullptr;

    void Do() override { newParent->add_child(node); }
    void Undo() override { oldParent->add_child(node); }
};

void HierarchyPanel::DrawNode(Node* node)
{
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (node->get_children().empty()) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (m_editor->selected() == node) flags |= ImGuiTreeNodeFlags_Selected;

    ImGui::PushID(node);
    bool open = ImGui::TreeNodeEx(node->get_name().c_str(), flags, "%s  %s", ICON_MDI_CUBE_OUTLINE,
                                  node->get_name().c_str());
    if (ImGui::IsItemClicked()) m_editor->set_selected(node);

    // drag this row to reparent it elsewhere in the tree (or onto the empty
    // space below the tree, see OnImGui(), to move it to the scene root)
    if (ImGui::BeginDragDropSource())
    {
        ImGui::SetDragDropPayload("HIERARCHY_NODE", &node, sizeof(Node*));
        ImGui::TextUnformatted(node->get_name().c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_NODE"))
        {
            Node* dragged = *(Node**)payload->Data;
            // reject dropping a node onto itself or one of its own
            // descendants — Node::add_child() also guards this (silent
            // no-op), but catching it here avoids queuing a Command that
            // would do nothing
            if (dragged != node && !dragged->is_ancestor_of(node))
            {
                m_pendingReparentNode = dragged;
                m_pendingReparentTarget = node;
                m_pendingReparentToRoot = false;
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem())
    {
        if (ImGui::MenuItem("Delete")) m_pendingDelete = node;
        ImGui::EndPopup();
    }

    if (open && !(flags & ImGuiTreeNodeFlags_Leaf))
    {
        for (Node* child : node->get_children())
            DrawNode(child);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void HierarchyPanel::OnImGui()
{
    if (!ImGui::Begin(m_name.c_str(), &m_active))
    {
        ImGui::End();
        return;
    }

    for (Node* child : m_editor->scene().root().get_children())
        DrawNode(child);

    // empty space below the tree: click clears selection; drag-drop here
    // reparents onto the scene root (dropping "out" of whatever it was in)
    ImGui::InvisibleButton("##hierarchy_empty", ImGui::GetContentRegionAvail());
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) m_editor->set_selected(nullptr);
    if (ImGui::BeginDragDropTarget())
    {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_NODE"))
        {
            m_pendingReparentNode = *(Node**)payload->Data;
            m_pendingReparentTarget = nullptr;
            m_pendingReparentToRoot = true;
        }
        ImGui::EndDragDropTarget();
    }

    ImGui::End();

    // tree mutations applied here, once, after the frame's traversal is
    // fully done — see the pending fields' own comment in the header
    if (m_pendingDelete)
    {
        Node* node = m_pendingDelete;
        m_pendingDelete = nullptr;

        // deleting the selected node (or an ancestor of it) would leave
        // InspectorPanel/the gizmo holding a dangling pointer next frame
        if (m_editor->selected() == node || node->is_ancestor_of(m_editor->selected()))
            m_editor->set_selected(nullptr);

        DeleteNodeCommand* cmd = new DeleteNodeCommand();
        cmd->node = node;
        cmd->parent = node->get_parent();
        m_editor->commands().Execute(cmd);
    }

    if (m_pendingReparentNode)
    {
        Node* node = m_pendingReparentNode;
        Node* newParent = m_pendingReparentToRoot ? &m_editor->scene().root() : m_pendingReparentTarget;
        m_pendingReparentNode = nullptr;
        m_pendingReparentTarget = nullptr;
        m_pendingReparentToRoot = false;

        if (newParent && newParent != node->get_parent())
        {
            ReparentNodeCommand* cmd = new ReparentNodeCommand();
            cmd->node = node;
            cmd->oldParent = node->get_parent();
            cmd->newParent = newParent;
            m_editor->commands().Execute(cmd);
        }
    }
}
