#include "HierarchyPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include "../Project.hpp"
#include <imgui.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/Node.hpp>
#include <scene/Node3D.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/Camera3D.hpp>
#include <scene/LightNode.hpp>

// Node is constructed unattached (not via Node::create_child, which attaches
// immediately) so Do()/Undo() can toggle attachment the same way
// DeleteNodeCommand does, just inverted.
struct CreateNodeCommand : EditorCommand
{
    Node* node = nullptr;
    Node* parent = nullptr;
    bool attached = false;

    void Do() override
    {
        parent->add_child(node);
        attached = true;
    }
    void Undo() override
    {
        parent->remove_child(node);
        attached = false;
    }
    ~CreateNodeCommand() override
    {
        if (!attached) delete node;
    }
};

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

struct MoveSiblingCommand : EditorCommand
{
    Node* node = nullptr;
    Node* parent = nullptr;
    bool earlier = true; // direction of Do(); Undo() is the opposite move

    void Do() override
    {
        if (earlier) parent->move_child_earlier(node);
        else parent->move_child_later(node);
    }
    void Undo() override
    {
        if (earlier) parent->move_child_later(node);
        else parent->move_child_earlier(node);
    }
};

void HierarchyPanel::DrawCreateMenu(Node* parent)
{
    if (!ImGui::BeginMenu("Create")) return;

    if (ImGui::MenuItem("Empty Node3D"))
    {
        m_pendingCreateParent = parent;
        m_pendingCreatePrimitive = -1;
    }
    if (ImGui::MenuItem("Camera"))
    {
        m_pendingCreateParent = parent;
        m_pendingCreatePrimitive = -2;
    }
    if (ImGui::MenuItem("Point Light"))
    {
        m_pendingCreateParent = parent;
        m_pendingCreatePrimitive = -4;
    }
    if (ImGui::MenuItem("Spot Light"))
    {
        m_pendingCreateParent = parent;
        m_pendingCreatePrimitive = -5;
    }
    ImGui::Separator();

    static const PrimitiveType kPrimitives[] = {PrimitiveType::Cube,     PrimitiveType::Sphere,
                                                PrimitiveType::Plane,    PrimitiveType::Cylinder,
                                                PrimitiveType::Cone,     PrimitiveType::Capsule,
                                                PrimitiveType::Torus};
    static const char* kLabels[] = {"Cube", "Sphere", "Plane", "Cylinder", "Cone", "Capsule", "Torus"};
    for (size_t i = 0; i < sizeof(kPrimitives) / sizeof(kPrimitives[0]); ++i)
    {
        if (ImGui::MenuItem(kLabels[i]))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = (int)kPrimitives[i];
        }
    }

    Project* project = m_editor->project();
    if (project && !project->assets().empty())
    {
        ImGui::Separator();
        if (ImGui::BeginMenu("Mesh Asset"))
        {
            for (const AssetEntry& asset : project->assets())
            {
                if (ImGui::MenuItem(asset.name.c_str()))
                {
                    m_pendingCreateParent = parent;
                    m_pendingCreatePrimitive = -3;
                    m_pendingCreateAssetName = asset.name;
                }
            }
            ImGui::EndMenu();
        }
    }

    ImGui::EndMenu();
}

static const char* NodeIcon(Node* node, bool hasChildren, bool open)
{
    switch (node->get_type())
    {
        case NT_MESHINSTANCE: return ICON_MDI_CUBE_OUTLINE;
        case NT_CAMERA3D: return ICON_MDI_CAMERA;
        case NT_LIGHT:
        case NT_POINTLIGHT:
        case NT_SPOTLIGHT: return ICON_MDI_LIGHTBULB_ON_OUTLINE;
        default:
            if (hasChildren) return open ? ICON_MDI_FOLDER_OPEN_OUTLINE : ICON_MDI_FOLDER_OUTLINE;
            return ICON_MDI_AXIS_ARROW;
    }
}

void HierarchyPanel::DrawNode(Node* node)
{
    bool hasChildren = !node->get_children().empty();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!hasChildren) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (m_editor->selected() == node) flags |= ImGuiTreeNodeFlags_Selected;

    ImGui::PushID(node);

    ImGuiID stateId = ImGui::GetID(node->get_name().c_str());
    bool wasOpen = hasChildren && ImGui::GetStateStorage()->GetBool(stateId, false);
    const char* icon = NodeIcon(node, hasChildren, wasOpen);

    bool open = ImGui::TreeNodeEx(node->get_name().c_str(), flags, "%s  %s", icon, node->get_name().c_str());
    if (ImGui::IsItemClicked()) m_editor->set_selected(node);

    // drag this row to reparent it elsewhere in the tree (or onto the empty
    // space below the tree, see OnImGui(), to move it to the scene root).
    // Hold Shift while dropping to become this row's SIBLING (attach to its
    // parent) instead of its child — "move up a level" in one drag.
    if (ImGui::BeginDragDropSource())
    {
        ImGui::SetDragDropPayload("HIERARCHY_NODE", &node, sizeof(Node*));
        ImGui::TextUnformatted(node->get_name().c_str());
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget())
    {
        ImGui::SetTooltip(ImGui::GetIO().KeyShift ? "Drop: move to same level as this"
                                                  : "Drop: make child of this (hold Shift for same level)");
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
                m_pendingReparentAsSibling = ImGui::GetIO().KeyShift;
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem())
    {
        DrawCreateMenu(node);
        ImGui::Separator();
        if (ImGui::MenuItem("Move Up"))
        {
            m_pendingMoveNode = node;
            m_pendingMoveEarlier = true;
        }
        if (ImGui::MenuItem("Move Down"))
        {
            m_pendingMoveNode = node;
            m_pendingMoveEarlier = false;
        }
        if (ImGui::MenuItem("Duplicate")) m_pendingDuplicate = node;
        ImGui::Separator();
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
    // reparents onto the scene root (dropping "out" of whatever it was in).
    // InvisibleButton asserts on a zero-size axis — content region avail can
    // be exactly (w,0) or (0,h) on early/degenerate layout frames (e.g. a
    // freshly docked panel before DockBuilder settles), so this is clamped
    // to at least 1px rather than passed through raw.
    ImVec2 emptyAvail = ImGui::GetContentRegionAvail();
    if (emptyAvail.x < 1.f) emptyAvail.x = 1.f;
    if (emptyAvail.y < 1.f) emptyAvail.y = 1.f;
    ImGui::InvisibleButton("##hierarchy_empty", emptyAvail);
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
    if (ImGui::BeginPopupContextItem())
    {
        DrawCreateMenu(&m_editor->scene().root());
        ImGui::EndPopup();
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

        // same idea for the scene's active camera — Scene::get_active_camera()
        // only self-heals a detached-but-still-attached-to-root pointer; once
        // this command's destructor actually frees the node (undo history
        // eviction), a still-set active_camera pointing at it would dangle
        Camera3D* activeCam = m_editor->scene().get_active_camera();
        if (activeCam && (static_cast<Node*>(activeCam) == node || node->is_ancestor_of(activeCam)))
            m_editor->scene().set_active_camera(nullptr);

        DeleteNodeCommand* cmd = new DeleteNodeCommand();
        cmd->node = node;
        cmd->parent = node->get_parent();
        m_editor->commands().Execute(cmd);
    }

    if (m_pendingReparentNode)
    {
        Node* node = m_pendingReparentNode;
        Node* newParent = m_pendingReparentToRoot ? &m_editor->scene().root() : m_pendingReparentTarget;
        if (newParent && m_pendingReparentAsSibling)
            newParent = newParent->get_parent() ? newParent->get_parent() : &m_editor->scene().root();
        m_pendingReparentNode = nullptr;
        m_pendingReparentTarget = nullptr;
        m_pendingReparentToRoot = false;
        m_pendingReparentAsSibling = false;

        if (newParent && newParent != node->get_parent())
        {
            ReparentNodeCommand* cmd = new ReparentNodeCommand();
            cmd->node = node;
            cmd->oldParent = node->get_parent();
            cmd->newParent = newParent;
            m_editor->commands().Execute(cmd);
        }
    }

    if (m_pendingCreateParent)
    {
        Node* parent = m_pendingCreateParent;
        int primitive = m_pendingCreatePrimitive;
        std::string assetName = m_pendingCreateAssetName;
        m_pendingCreateParent = nullptr;
        m_pendingCreatePrimitive = -1;
        m_pendingCreateAssetName.clear();

        Node* node;
        if (primitive == -1)
        {
            node = new Node3D("Node3D");
        }
        else if (primitive == -2)
        {
            Camera3D* cam = CreateCamera(parent, "Camera");
            parent->remove_child(cam); // re-attached by CreateNodeCommand::Do() below, undoably
            node = cam;
        }
        else if (primitive == -3)
        {
            MeshInstance* mi = CreateAssetMeshInstance(parent, assetName, assetName);
            if (mi) parent->remove_child(mi); // re-attached by CreateNodeCommand::Do() below, undoably
            node = mi;
        }
        else if (primitive == -4)
        {
            PointLight* light = CreatePointLight(parent, "PointLight");
            light->set_position(0.f, 2.f, 0.f); // elevated a bit — sitting at the exact origin is easy to bury inside other geometry
            // LightNode::intensity's own default (1.0) is close to
            // invisible against the shader's attenuation falloff — see
            // demos/shadows/main.cpp, which needs 60+ for a point light at
            // ordinary scene scale. This is a friendlier starting point,
            // not a "correct" physical value; still tune it per-light.
            light->intensity = 25.f;
            parent->remove_child(light); // re-attached by CreateNodeCommand::Do() below, undoably
            node = light;
        }
        else if (primitive == -5)
        {
            SpotLight* light = CreateSpotLight(parent, "SpotLight");
            // a spot light's default orientation (identity rotation, aimed
            // along -Z) hits nothing unless it happens to already face the
            // scene — aim it at the origin from above so it lands on
            // whatever's actually there, like a point light does for free
            light->set_position(0.f, 4.f, 2.f);
            light->look_at(Vec3(0.f, 0.f, 0.f));
            light->intensity = 60.f; // see the point light comment above — 1.0 is nearly invisible
            parent->remove_child(light); // re-attached by CreateNodeCommand::Do() below, undoably
            node = light;
        }
        else
        {
            PrimitiveType type = (PrimitiveType)primitive;
            MeshInstance* mi = CreatePrimitiveMeshInstance(parent, type, PrimitiveTypeName(type));
            parent->remove_child(mi); // re-attached by CreateNodeCommand::Do() below, undoably
            mi->set_material(m_editor->scene().create_material(0.7f, 0.7f, 0.7f));
            node = mi;
        }

        CreateNodeCommand* cmd = new CreateNodeCommand();
        cmd->node = node;
        cmd->parent = parent;
        cmd->attached = false;
        m_editor->commands().Execute(cmd);
        m_editor->set_selected(node);
    }

    if (m_pendingMoveNode)
    {
        Node* node = m_pendingMoveNode;
        bool earlier = m_pendingMoveEarlier;
        m_pendingMoveNode = nullptr;

        if (Node* parent = node->get_parent())
        {
            MoveSiblingCommand* cmd = new MoveSiblingCommand();
            cmd->node = node;
            cmd->parent = parent;
            cmd->earlier = earlier;
            m_editor->commands().Execute(cmd);
        }
    }

    if (m_pendingDuplicate)
    {
        Node* source = m_pendingDuplicate;
        m_pendingDuplicate = nullptr;

        if (Node* parent = source->get_parent())
        {
            Node* clone = CloneNode(source, parent, m_editor->scene());
            if (clone)
            {
                parent->remove_child(clone); // re-attached by CreateNodeCommand::Do() below, undoably
                CreateNodeCommand* cmd = new CreateNodeCommand();
                cmd->node = clone;
                cmd->parent = parent;
                cmd->attached = false;
                m_editor->commands().Execute(cmd);
                m_editor->set_selected(clone);
            }
        }
    }
}
