#pragma once

#include "scene/Node3D.hpp"
#include <vector>

// A set of "connection points" for game code to use however it needs —
// patrol routes, spline control points, spawn markers, AI graph nodes.
// Points are stored in LOCAL space (relative to this node's own Node3D
// transform), unlike GrassSystemNode's clumps — moving/rotating the node
// moves the whole set of points together, the same as every other Node3D
// in the tree, not a special case. No GPU resource of its own: the editor
// draws the points/path as gizmo lines (SceneRenderer::draw_waypoint_path),
// a game just reads points() directly.
class WayPointNode : public Node3D
{
public:
    static constexpr NodeType ClassType = NT_WAYPOINT;

    explicit WayPointNode(const std::string& name = "WayPoint") : Node3D(name) { m_type = NT_WAYPOINT; }

    bool is_a(NodeType t) const override { return t == NT_WAYPOINT || Node3D::is_a(t); }

    const std::vector<Vec3>& points() const { return m_points; }
    void add_point(const Vec3& localPos) { m_points.push_back(localPos); }
    void remove_point(int index)
    {
        if (index >= 0 && index < (int)m_points.size()) m_points.erase(m_points.begin() + index);
    }
    void move_point(int index, const Vec3& localPos)
    {
        if (index >= 0 && index < (int)m_points.size()) m_points[index] = localPos;
    }
    // wholesale replace (undo/redo, scene load)
    void set_points(const std::vector<Vec3>& pts) { m_points = pts; }

    bool closed = false; // draw/treat the last point as connecting back to the first (a patrol loop)

private:
    std::vector<Vec3> m_points;
};
