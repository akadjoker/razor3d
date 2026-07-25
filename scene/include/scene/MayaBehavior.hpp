#pragma once

#include "scene/Behavior.hpp"
#include "scene/Math.hpp"

// Maya-style camera (ported from tmp/core's MayaCameraController):
//   Alt+LMB  orbit      Alt+MMB  pan      wheel / Alt+RMB  zoom
// Writes position + look_at(target) on the target (1st Node3D ancestor).
// Ported from tmp/core/include/MayaBehavior.hpp.
class MayaBehavior : public Behavior
{
public:
    static constexpr NodeType ClassType = NT_BEHAVIOR_MAYA;

    explicit MayaBehavior(const std::string& name = "Maya");

    bool is_a(NodeType t) const override { return t == NT_BEHAVIOR_MAYA || Behavior::is_a(t); }

    void set_target_point(const Vec3& t) { m_target = t; }
    const Vec3& get_target_point() const { return m_target; }
    void set_distance(float d) { m_distance = d; }
    float get_distance() const { return m_distance; }
    void set_distance_limits(float mn, float mx) { m_minDist = mn; m_maxDist = mx; }
    float get_min_distance() const { return m_minDist; }
    float get_max_distance() const { return m_maxDist; }
    void set_orbit_speed(float s) { m_orbitSpeed = s; }
    float get_orbit_speed() const { return m_orbitSpeed; }
    void set_pan_speed(float s) { m_panSpeed = s; }
    float get_pan_speed() const { return m_panSpeed; }
    void set_zoom_speed(float s) { m_zoomSpeed = s; }
    float get_zoom_speed() const { return m_zoomSpeed; }

protected:
    void _ready() override;
    void on_process(Node3D& target, float dt) override;

private:
    Vec3 m_target{0, 0, 0};
    float m_distance = 12.0f, m_minDist = 0.5f, m_maxDist = 1000.0f;
    float m_orbitSpeed = 0.4f, m_panSpeed = 0.05f, m_zoomSpeed = 1.0f;
    float m_yaw = 0.0f, m_pitch = 20.0f; // degrees
};
