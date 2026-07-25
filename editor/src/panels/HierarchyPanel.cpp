#include "HierarchyPanel.hpp"
#include "../Editor.hpp"
#include "../Command.hpp"
#include "../Project.hpp"
#include "../AssetImporter.hpp"
#include <imgui.h>
#include <IconsMaterialDesignIcons.h>
#include <scene/Node.hpp>
#include <scene/Node3D.hpp>
#include <scene/MeshInstance.hpp>
#include <scene/Camera3D.hpp>
#include <scene/LightNode.hpp>
#include <scene/LensFlareNode.hpp>
#include <scene/BillboardNode.hpp>
#include <scene/WaterNode.hpp>
#include <scene/OceanNode.hpp>
#include <scene/MirrorNode.hpp>
#include <scene/GrassSystemNode.hpp>
#include <scene/WayPointNode.hpp>
#include <scene/TerrainNode.hpp>
#include <scene/TerrainLodNode.hpp>
#include <scene/InfiniteTerrainNode.hpp>
#include <scene/TiledTerrainNode.hpp>
#include <scene/TerrainPagingNode.hpp>
#include <scene/SkinnedMeshInstance.hpp>
#include <scene/ParticleSystemNode.hpp>
#include <scene/TreeSystemNode.hpp>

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

    if (ImGui::BeginMenu("Special Nodes"))
    {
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
        if (ImGui::MenuItem("Mesh Instance"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -6;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a shape and dimensions in the Inspector, or assign an imported mesh");
        if (ImGui::MenuItem("Lens Flare"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -7;
        }
        if (ImGui::MenuItem("Billboard"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -8;
        }
        if (ImGui::MenuItem("Water"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -9;
        }
        if (ImGui::MenuItem("Ocean"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -10;
        }
        if (ImGui::MenuItem("Mirror"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -11;
        }
        if (ImGui::MenuItem("Grass"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -12;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a texture in the Inspector, then use Paint mode to scatter clumps");
        if (ImGui::MenuItem("WayPoint"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -13;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Starts with one point at the 3D cursor — add more from the Inspector");
        if (ImGui::MenuItem("Terrain"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -14;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a heightmap image and dimensions in the Inspector");
        if (ImGui::MenuItem("Particle System"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -15;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Spawns with a small default fire/glow setup — tweak it in the Inspector");
        if (ImGui::MenuItem("Tree System"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -16;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a texture in the Inspector, then use Paint mode to scatter trees");
        if (ImGui::MenuItem("Terrain (LOD)"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -17;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a heightmap in the Inspector; camera-distance LOD + height-paint brush");
        if (ImGui::MenuItem("Terrain (Infinite)"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -18;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a tileable heightmap in the Inspector; tiles endlessly around the camera");
        if (ImGui::MenuItem("Terrain (Tiled)"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -19;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — set map size + atlas in the Inspector, then paint tile IDs");
        if (ImGui::MenuItem("Terrain (Paging)"))
        {
            m_pendingCreateParent = parent;
            m_pendingCreatePrimitive = -20;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Blank — pick a heightmap + extent in the Inspector; streams pages around the camera");
        ImGui::EndMenu();
    }

    // "2D" used to be its own menu here with just Plane in it — a
    // placeholder category name implying 2D-specific behavior (sprite/
    // billboard semantics, layering) that plain Plane doesn't have at all.
    // Real 2D support is a whole separate design effort (Unity-2D style:
    // depth+layers through this same 3D pipeline, not a flat sprite
    // renderer — see CLAUDE.md), explicitly saved for last and not started.
    // Folded Plane into 3D so the menu stops implying support that isn't
    // there yet.
    static const PrimitiveType k3DPrimitives[] = {PrimitiveType::Cube,     PrimitiveType::Sphere,
                                                  PrimitiveType::Plane,   PrimitiveType::Cylinder,
                                                  PrimitiveType::Cone,    PrimitiveType::Capsule,
                                                  PrimitiveType::Torus};
    static const char* k3DLabels[] = {"Cube", "Sphere", "Plane", "Cylinder", "Cone", "Capsule", "Torus"};
    if (ImGui::BeginMenu("3D"))
    {
        for (size_t i = 0; i < sizeof(k3DPrimitives) / sizeof(k3DPrimitives[0]); ++i)
        {
            if (ImGui::MenuItem(k3DLabels[i]))
            {
                m_pendingCreateParent = parent;
                m_pendingCreatePrimitive = (int)k3DPrimitives[i];
            }
        }
        ImGui::EndMenu();
    }

    Project* project = m_editor->project();
    if (project && !project->assets().empty())
    {
        if (ImGui::BeginMenu("Mesh Asset"))
        {
            for (const AssetEntry& asset : project->assets())
            {
                if (!IsSupportedMeshFile(asset.relativePath)) continue;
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
        case NT_LENSFLARE: return ICON_MDI_FLARE;
        case NT_BILLBOARD: return ICON_MDI_IMAGE_OUTLINE;
        case NT_WATER:
        case NT_OCEAN: return ICON_MDI_WAVES;
        case NT_MIRROR: return ICON_MDI_REFLECT_HORIZONTAL;
        case NT_GRASSSYSTEM: return ICON_MDI_SPROUT;
        case NT_TERRAIN:
        case NT_TERRAINLOD: return ICON_MDI_TERRAIN;
        case NT_TILEDTERRAIN: return ICON_MDI_GRID;
        case NT_TERRAINPAGING: return ICON_MDI_LAYERS;
        case NT_SKINNEDMESH: return ICON_MDI_RUN;
        case NT_INFINITETERRAIN: return ICON_MDI_MAP;
        case NT_PARTICLESYSTEM: return ICON_MDI_FIREWORK;
        case NT_TREESYSTEM: return ICON_MDI_PINE_TREE;
        case NT_WAYPOINT: return ICON_MDI_MAP_MARKER_PATH;
        case NT_BEHAVIOR:
        case NT_BEHAVIOR_FREEFLY:
        case NT_BEHAVIOR_ORBIT:
        case NT_BEHAVIOR_FOLLOW:
        case NT_BEHAVIOR_OSCILLATE:
        case NT_BEHAVIOR_ROTATOR:
        case NT_BEHAVIOR_MAYA:
        case NT_BEHAVIOR_CHARACTER: return ICON_MDI_COGS;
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

        // every new node spawns at the 3D cursor (Blender-style) instead of
        // always at the world origin — see ViewportPanel's Shift+Click
        const Vec3& cursor = m_editor->cursor_pos();

        Node* node;
        if (primitive == -1)
        {
            Node3D* n3d = new Node3D("Node3D");
            n3d->set_position(cursor.x, cursor.y, cursor.z);
            node = n3d;
        }
        else if (primitive == -2)
        {
            Camera3D* cam = CreateCamera(parent, "Camera");
            cam->set_position(cursor.x, cursor.y, cursor.z);
            parent->remove_child(cam); // re-attached by CreateNodeCommand::Do() below, undoably
            node = cam;
        }
        else if (primitive == -3)
        {
            // the asset registries (Mesh vs SkinnedMesh) are separate and a
            // name is never in both — try the static/morph path first (the
            // common case), fall back to skeletal (see AssetImporter::
            // IsSkeletalCandidateFile for why .h3d/.b3d/.ms3d can be either)
            MeshInstance* mi = CreateAssetMeshInstance(parent, assetName, assetName);
            if (mi)
            {
                mi->set_position(cursor.x, cursor.y, cursor.z);
                parent->remove_child(mi); // re-attached by CreateNodeCommand::Do() below, undoably
                node = mi;
            }
            else
            {
                SkinnedMeshInstance* sk = CreateAssetSkinnedMeshInstance(parent, assetName, assetName);
                if (sk)
                {
                    sk->set_position(cursor.x, cursor.y, cursor.z);
                    parent->remove_child(sk); // re-attached by CreateNodeCommand::Do() below, undoably
                }
                node = sk;
            }
        }
        else if (primitive == -4)
        {
            PointLight* light = CreatePointLight(parent, "PointLight");
            // elevated a bit above the cursor — sitting at the exact spawn
            // point is easy to bury inside other geometry
            light->set_position(cursor.x, cursor.y + 2.f, cursor.z);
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
            // scene — aim it at the cursor from above so it lands on
            // whatever's actually there, like a point light does for free
            light->set_position(cursor.x, cursor.y + 4.f, cursor.z + 2.f);
            light->look_at(cursor);
            light->intensity = 60.f; // see the point light comment above — 1.0 is nearly invisible
            parent->remove_child(light); // re-attached by CreateNodeCommand::Do() below, undoably
            node = light;
        }
        else if (primitive == -6)
        {
            // no mesh assigned — the Inspector's shape/dims picker (or the
            // Asset combo) fills it in once this instance is selected
            MeshInstance* mi = new MeshInstance("MeshInstance");
            mi->set_position(cursor.x, cursor.y, cursor.z);
            node = mi;
        }
        else if (primitive == -7)
        {
            LensFlareNode* flare = new LensFlareNode("LensFlare");
            flare->set_position(cursor.x, cursor.y, cursor.z);
            flare->init_default_flares(); // good-looking default set, matching the class's own intent
            node = flare;
        }
        else if (primitive == -8)
        {
            // no texture assigned — the Inspector's texture combo fills it
            // in once this instance is selected, same "blank until picked"
            // shape as Mesh Instance above
            BillboardNode* bb = new BillboardNode("Billboard");
            bb->set_position(cursor.x, cursor.y, cursor.z);
            node = bb;
        }
        else if (primitive == -9)
        {
            WaterNode* water = new WaterNode("Water");
            water->set_position(cursor.x, cursor.y, cursor.z);
            node = water;
        }
        else if (primitive == -10)
        {
            OceanNode* ocean = new OceanNode("Ocean");
            ocean->set_position(cursor.x, cursor.y, cursor.z);
            node = ocean;
        }
        else if (primitive == -11)
        {
            MirrorNode* mirror = new MirrorNode("Mirror");
            mirror->set_position(cursor.x, cursor.y, cursor.z);
            // faces along local +Y (see MirrorNode.hpp) — tilt 90° so it
            // reads as a vertical wall mirror by default, the common case;
            // rotate further in the Inspector for a floor puddle etc.
            mirror->set_euler(Vec3(-90.f * (3.14159265f / 180.f), 0.f, 0.f));
            node = mirror;
        }
        else if (primitive == -12)
        {
            // position is a pure locator for finding it in the Hierarchy/
            // Viewport gizmo — draw_grass() applies no model matrix (see
            // CLAUDE.md gotcha), so moving this node never moves the
            // clumps themselves, only where painted world-space positions
            // land is what matters. One clump at the cursor (world-space,
            // same as every Paint Mode stroke) so it isn't invisible/empty
            // until Paint Mode is turned on — same "lands at the cursor for
            // free" convention as WayPoint's first point above.
            GrassSystemNode* grass = new GrassSystemNode("Grass");
            grass->set_position(cursor.x, cursor.y, cursor.z);
            grass->addClump(cursor);
            grass->build();
            node = grass;
        }
        else if (primitive == -13)
        {
            // node sits at the cursor and the first point is local (0,0,0)
            // — together that lands point 0 exactly at the cursor, same
            // "create at cursor" convention every other entry here uses
            WayPointNode* wp = new WayPointNode("WayPoint");
            wp->set_position(cursor.x, cursor.y, cursor.z);
            wp->add_point(Vec3(0.f, 0.f, 0.f));
            node = wp;
        }
        else if (primitive == -14)
        {
            // blank — no mesh until the Inspector's heightmap/dims picker
            // "Create" is used, same "blank until picked" shape as Mesh
            // Instance/Grass above
            TerrainNode* terrain = new TerrainNode("Terrain");
            terrain->set_position(cursor.x, cursor.y, cursor.z);
            node = terrain;
        }
        else if (primitive == -15)
        {
            // unlike Grass/Terrain, no external asset pick is required to
            // see something — the node's own ctor defaults (continuous
            // point emitter, additive white quad) already simulate/render
            // out of the box, so it spawns pre-configured as a small
            // fire/glow burst instead of blank
            ParticleSystemNode* ps = new ParticleSystemNode("Particles", 200);
            ps->set_position(cursor.x, cursor.y, cursor.z);
            ps->blend = ParticleBlendMode::Additive;
            ps->setContinuous(20.f)
                ->setShapeSphere(0.2f)
                ->setSpeed(0.5f, 1.5f)
                ->setLifetime(0.6f, 1.2f)
                ->setSize(Vec2(0.4f, 0.4f), Vec2(0.05f, 0.05f))
                ->setColor(Vec4(1.f, 0.8f, 0.3f, 1.f), Vec4(1.f, 0.2f, 0.05f, 0.f));
            node = ps;
        }
        else if (primitive == -16)
        {
            // one tree at the cursor (renders as a plain white cross-quad
            // via draw_trees()'s own texture fallback until a real texture
            // is picked) so it isn't invisible/empty until Paint Mode is
            // turned on — same convention as Grass above
            TreeSystemNode* trees = new TreeSystemNode("Trees");
            trees->set_position(cursor.x, cursor.y, cursor.z);
            trees->addTree(cursor, Vec2(4.2f, 6.f));
            trees->build();
            node = trees;
        }
        else if (primitive == -17)
        {
            // blank — no mesh until the Inspector's heightmap/dims picker
            // "Create" is used, same shape as TerrainNode above
            TerrainLodNode* lod = new TerrainLodNode("TerrainLod");
            lod->set_position(cursor.x, cursor.y, cursor.z);
            node = lod;
        }
        else if (primitive == -18)
        {
            // blank — no base heightmap until the Inspector's picker
            // "Create" is used
            InfiniteTerrainNode* inf = new InfiniteTerrainNode("InfiniteTerrain");
            inf->set_position(cursor.x, cursor.y, cursor.z);
            node = inf;
        }
        else if (primitive == -19)
        {
            // blank — no tilemap until the Inspector's size/atlas picker
            // "Create" is used
            TiledTerrainNode* tiled = new TiledTerrainNode(8, 1.f, 1, 0, "TiledTerrain");
            tiled->set_position(cursor.x, cursor.y, cursor.z);
            node = tiled;
        }
        else if (primitive == -20)
        {
            // blank — no heightmap/extent until the Inspector's picker
            // "Create" is used
            TerrainPagingNode* paging = new TerrainPagingNode("TerrainPaging");
            paging->set_position(cursor.x, cursor.y, cursor.z);
            node = paging;
        }
        else
        {
            PrimitiveType type = (PrimitiveType)primitive;
            MeshInstance* mi = CreatePrimitiveMeshInstance(parent, type, PrimitiveTypeName(type));
            mi->set_position(cursor.x, cursor.y, cursor.z);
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
