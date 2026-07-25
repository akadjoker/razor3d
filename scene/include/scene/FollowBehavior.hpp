#pragma once

#include "scene/Behavior.hpp"
#include "scene/Math.hpp"

class Node3D;

// Makes the target FOLLOW another Node3D, at a (world) offset, with
// optional smoothing (lerp) and, optionally, looking at the followed node.
// Chase cam / companion.
// Ported from tmp/core/include/FollowBehavior.hpp.
class FollowBehavior : public Behavior
{
public:
    static constexpr NodeType ClassType = NT_BEHAVIOR_FOLLOW;

    explicit FollowBehavior(const std::string& name = "Follow");

    bool is_a(NodeType t) const override { return t == NT_BEHAVIOR_FOLLOW || Behavior::is_a(t); }

    void set_follow(Node3D* node) { m_follow = node; } // non-owning
    void set_offset(const Vec3& o) { m_offset = o; }
    const Vec3& get_offset() const { return m_offset; }
    void set_smooth(float s) { m_smooth = s; } // 0 = instant, >0 = lerp/sec
    float get_smooth() const { return m_smooth; }
    void set_look_at(bool on) { m_lookAt = on; }
    bool get_look_at() const { return m_lookAt; }

protected:
    void on_process(Node3D& target, float dt) override;

private:
    Node3D* m_follow = nullptr;
    Vec3 m_offset{0, 4, 10};
    float m_smooth = 6.0f;
    bool m_lookAt = true;
};
