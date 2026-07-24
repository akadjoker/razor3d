#pragma once
#include "scene/Material.hpp"
#include <coregl/gl_texture.hpp>

// Metallic/roughness PBR — normal-mapped Cook-Torrance direct lighting
// against the scene's sun (SceneRenderer::draw_view's kPbr shader). See
// ReflectiveMaterial.hpp for why this is its own Material subclass rather
// than fields bolted onto the base Material.
class PBRMaterial : public Material
{
public:
    static constexpr MaterialKind Kind = MaterialKind::PBR;
    PBRMaterial() { kind = Kind; }
    explicit PBRMaterial(const Vec3& color) : Material(color) { kind = Kind; }

    gl::Texture* normal_map = nullptr; // tangent-space, null = geometric normal only
    float metallic = 0.f;              // 0 = dielectric, 1 = metal
    float roughness = 0.5f;
};
