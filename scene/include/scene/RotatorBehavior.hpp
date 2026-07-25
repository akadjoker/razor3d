#pragma once

#include "scene/Behavior.hpp"
#include "scene/Math.hpp"

// Continuously rotates the target around a local axis (degrees/second).
// Useful for showcase objects, platforms, etc.
// Ported from tmp/core/include/RotatorBehavior.hpp.
class RotatorBehavior : public Behavior
{
public:
    static constexpr NodeType ClassType = NT_BEHAVIOR_ROTATOR;

    explicit RotatorBehavior(const std::string& name = "Rotator");

    bool is_a(NodeType t) const override { return t == NT_BEHAVIOR_ROTATOR || Behavior::is_a(t); }

    void set_axis(const Vec3& axis) { m_axis = axis.normalized(); }
    const Vec3& get_axis() const { return m_axis; }
    void set_speed(float deg_per_sec) { m_speed = deg_per_sec; }
    float get_speed() const { return m_speed; }

protected:
    void on_process(Node3D& target, float dt) override;

private:
    Vec3 m_axis{0, 1, 0};
    float m_speed = 45.0f;
};
