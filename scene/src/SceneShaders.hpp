#pragma once

// All built-in GLSL of the scene renderer, in one place. Every body is
// version-less: SceneRenderer prepends gl::Renderer::ShaderHeader(stage),
// which supplies the GLSL version, precision qualifiers and the clip-plane
// macros (CLIP_VARYING / CLIP_SETUP / CLIP_APPLY) for the platform.

// GPU skinning vertex shader: kFwdVS plus the weights stream (locations 4
// ids as float, 5 weights) and the bone palette. Links against the SAME
// kFwdFS, so skinned meshes get the full forward lighting/shadow path.
static const char* kSkinnedVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_tangent;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec4 a_boneIds;
layout(location = 5) in vec4 a_weights;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform mat4 u_view;
uniform vec4 u_clipPlane;
uniform mat4 u_bones[80];
out vec3 v_normal;
out vec3 v_normalView; // for the SSAO G-buffer (COLOR1) — view-space, matches kSSAO_FS's space
out vec2 v_uv;
out vec3 v_worldPos;
out float v_viewDepth;
CLIP_VARYING
void main()
{
    mat4 skin = u_bones[int(a_boneIds.x)] * a_weights.x +
                u_bones[int(a_boneIds.y)] * a_weights.y +
                u_bones[int(a_boneIds.z)] * a_weights.z +
                u_bones[int(a_boneIds.w)] * a_weights.w;
    vec4 skinned = skin * vec4(a_position, 1.0);
    vec4 worldPos = u_model * skinned;
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * (mat3(skin) * a_normal));
    v_normalView = normalize(mat3(u_view) * v_normal);
    v_uv = a_uv;
    v_viewDepth = -(u_view * worldPos).z;
    CLIP_SETUP(dot(worldPos, u_clipPlane));
    gl_Position = u_viewProj * worldPos;
}
)";

// ── built-in forward shader (lambert + ambient, diffuse map, clip plane) ──
// All shader bodies are version-less: Renderer::ShaderHeader() is prepended
// at init, providing the right GLSL version, precision and clip macros for
// the platform (desktop GL / ES / WebGL2).
static const char* kFwdVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_tangent;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform mat4 u_view;
uniform vec4 u_clipPlane;
out vec3 v_normal;
out vec3 v_normalView; // for the SSAO G-buffer (COLOR1) — view-space, matches kSSAO_FS's space
out vec2 v_uv;
out vec3 v_worldPos;
out float v_viewDepth;
CLIP_VARYING
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * a_normal);
    v_normalView = normalize(mat3(u_view) * v_normal);
    v_uv = a_uv;
    v_viewDepth = -(u_view * worldPos).z;
    CLIP_SETUP(dot(worldPos, u_clipPlane));
    gl_Position = u_viewProj * worldPos;
}
)";

// ── lightmapped PBR forward pass: same Cook-Torrance direct-sun term as
// kPbrVS/FS (normal map, metallic/roughness — Sponza's own materials need
// this, a flat diffuse×lightmap pass would lose all their normal-mapped
// detail), but with the CSM shadow sample dropped entirely (shadowFactor
// hardcoded to 1.0 — that sampling cost/harshness on huge static scenes is
// exactly what baking a lightmap is meant to avoid) and the baked lightmap
// added on top as indirect GI, replacing the plain `u_ambient` term.
// Independent shader program, NOT shared with kSkinnedVS (skinned meshes
// never carry lightmaps) — a shared-program attribute-layout mismatch
// between kFwdVS/kSkinnedVS broke shader linking once, keeping this fully
// separate avoids that class of bug entirely. ──
static const char* kLmVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_tangent;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec2 a_uv2;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform mat4 u_view;
uniform vec4 u_clipPlane;
out vec3 v_normal;
out vec3 v_normalView; // SSAO G-buffer (COLOR1), same convention as kFwdVS
out vec3 v_tangent;
out float v_tangentSign;
out vec2 v_uv;
out vec2 v_uv2;
out vec3 v_worldPos;
CLIP_VARYING
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * a_normal);
    v_normalView = normalize(mat3(u_view) * v_normal);
    v_tangent = normalize(mat3(u_model) * a_tangent.xyz);
    v_tangentSign = a_tangent.w;
    v_uv = a_uv;
    v_uv2 = a_uv2;
    CLIP_SETUP(dot(worldPos, u_clipPlane));
    gl_Position = u_viewProj * worldPos;
}
)";

static const char* kLmFS = R"(
in vec3 v_normal;
in vec3 v_normalView;
in vec3 v_tangent;
in float v_tangentSign;
in vec2 v_uv;
in vec2 v_uv2;
in vec3 v_worldPos;
layout(location = 0) out vec4 OutColor;
layout(location = 1) out vec4 OutNormal;

uniform vec3 u_baseColor;
uniform sampler2D u_albedo;
uniform sampler2D u_normalMap; // tangent-space, flat (0.5,0.5,1) when unbound
uniform sampler2D u_lightmap;  // baked indirect GI, sampled via v_uv2
uniform float u_metallic;
uniform float u_roughness;
uniform vec3 u_lightDir;
uniform vec3 u_cameraPos;
CLIP_VARYING

float DistributionGGX(vec3 N, vec3 H, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    return a2 / (3.14159265 * denom * denom + 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float GeometrySmith(float NdotV, float NdotL, float roughness)
{
    return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void main()
{
    CLIP_APPLY;

    vec4 albedoTex = texture(u_albedo, v_uv);
    vec3 albedo = albedoTex.rgb * u_baseColor;

    vec3 N = normalize(v_normal);
    vec3 T = normalize(v_tangent - N * dot(N, v_tangent));
    vec3 B = cross(N, T) * v_tangentSign;
    mat3 TBN = mat3(T, B, N);
    vec3 nmap = texture(u_normalMap, v_uv).xyz * 2.0 - 1.0;
    N = normalize(TBN * nmap);

    vec3 V = normalize(u_cameraPos - v_worldPos);
    vec3 L = normalize(-u_lightDir);
    vec3 H = normalize(V + L);

    float NdotV = max(dot(N, V), 0.0001);
    float NdotL = max(dot(N, L), 0.0);

    vec3 F0 = mix(vec3(0.04), albedo, u_metallic);
    float NDF = DistributionGGX(N, H, u_roughness);
    float G = GeometrySmith(NdotV, NdotL, u_roughness);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 numerator = NDF * G * F;
    float denom = 4.0 * NdotV * NdotL + 1e-4;
    vec3 specular = numerator / denom;

    vec3 kS = F;
    vec3 kD = (vec3(1.0) - kS) * (1.0 - u_metallic);

    // no CSM shadow test on the direct term (see the block comment above)
    // — the baked lightmap's alpha channel stands in for it instead
    // (LightmapBaker writes 1=sun-visible, 0=occluded there), since the
    // bake is the only thing that can represent this mesh in shadow at all.
    vec4 lm = texture(u_lightmap, v_uv2);
    vec3 direct = (kD * albedo / 3.14159265 + specular) * NdotL * lm.a;
    vec3 gi = lm.rgb * albedo;

    OutColor = vec4(gi + direct, albedoTex.a);
    OutNormal = vec4(normalize(v_normalView), 0.0);
}
)";

// ── BSP lightmapped shader: no tangents, uv2 for lightmap ──────────────────
// Vertex: pos(0) normal(1) uv(3) uv2(4)  —  no tangent(2)
// Fragment: diffuse * lightmap * lambert, no shadows
static const char* kBSP_VS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec2 a_uv2;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform mat4 u_view;
uniform vec4 u_clipPlane;
out vec3 v_normal;
out vec2 v_uv;
out vec2 v_uv2;
out vec3 v_worldPos;
out float v_viewDepth;
CLIP_VARYING
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * a_normal);
    v_uv = a_uv;
    v_uv2 = a_uv2;
 
    CLIP_SETUP(dot(worldPos, u_clipPlane));
    gl_Position = u_viewProj * worldPos;
}
)";

// BSP fragment: lambert diffuse + ambient, no specular, no CSM, no point
// lights — the lightmap already baked the global illumination.
static const char* kBSP_FS = R"(
in vec3 v_normal;
in vec2 v_uv;
in vec2 v_uv2;
 
 
out vec4 OutColor;

uniform vec3 u_baseColor;

uniform sampler2D u_diffuse;   // albedo
uniform sampler2D u_detail;    // lightmap
uniform vec3 u_cameraPos;
CLIP_VARYING

void main()
{
    vec4 tex = texture(u_diffuse, v_uv);
    vec3 albedo = tex.rgb * u_baseColor;
    vec3 lm     = texture(u_detail, v_uv2).rgb;
    vec3 lit = albedo * lm * 6.0;

    // Alpha carried through for shader-script surfaces drawn in the blend
    // pass (glass/flames/fences — see BspInstance materials' `blend` flag,
    // SceneRenderer's BSP draw loop). Opaque surfaces ignore it (blending
    // is off), so this is free for them.
    OutColor = vec4(lit, tex.a);
    CLIP_APPLY
}
)";

// Blinn-phong + CSM. Occlusion sampling: Poisson-disk PCF on the two near
// cascades (soft, no banding up close), 5x5 grid PCF on the far ones
// (cheaper where nobody can tell). Slope-scaled bias grows per cascade;
// the fragment is offset along its normal before the light-space transform;
// adjacent cascades cross-fade over the last 15% of each split so the
// transition line never shows. 

static const char* kFwdFS = R"(
in vec3 v_normal;
in vec3 v_normalView;
in vec2 v_uv;
in vec3 v_worldPos;
in float v_viewDepth;
layout(location = 0) out vec4 OutColor;
layout(location = 1) out vec4 OutNormal; // SSAO G-buffer (COLOR1) — ignored when unbound

uniform vec3 u_baseColor;
uniform vec3 u_lightDir; // direction the light travels (sun -> ground)
uniform vec3 u_ambient;  // fill light added on top of the sun term
uniform float u_unlit;
uniform sampler2D u_diffuse;
uniform sampler2D u_detail; // mid-gray neutral
uniform float u_detailScale;
uniform vec3 u_cameraPos;
uniform vec2 u_specular; // x = strength, y = shininess
uniform sampler2DArray u_shadowMap;
uniform mat4 u_lightViewProj[4];
uniform float u_splits[4]; // far edge of each cascade, in view depth
uniform int u_cascadeCount; // 0 = shadows off
uniform int u_showCascades;
uniform vec2 u_shadowMapSize;
// world-space push-along-normal before sampling the shadow map, to dodge
// self-shadow acne. A fixed constant tuned for one demo's object scale
// becomes visibly wrong (peter-panning/detached shadows) at another scale
// — e.g. a small-scale scene where a whole character is ~1 world unit
// tall makes a 0.05-unit push ~5% of its height. Each SceneRenderer user
// sets this via set_shadow_normal_bias() to match its own scene scale.
uniform float u_shadowNormalBias;
// debug (SceneRenderer::set_debug_shadow_clip): tints a fragment magenta
// instead of shading it normally whenever its shadow-space projection
// falls outside the active cascade's own light-space box — a hard,
// un-fadeable snap to "fully lit" (see shadowOcclusion's early-out) that
// no amount of bias/polygon-offset tuning can fix, since the point isn't
// being tested against the shadow map at all at that point, it's just
// assumed unshadowed. Distinguishes that failure mode from ordinary
// per-pixel bias artifacts.
uniform int u_debugShadowClip;

// ── local lights (point/spot), up to 4 of each ──
uniform int u_pointCount;
uniform vec4 u_pointPosRange[4]; // xyz position, w range
uniform vec4 u_pointColor[4];    // rgb premultiplied by intensity, w shadow slot (-1 none)
uniform samplerCube u_pointShadow0;
uniform samplerCube u_pointShadow1;
uniform int u_spotCount;
uniform vec4 u_spotPosRange[4];   // xyz position, w range
uniform vec4 u_spotDirInner[4];   // xyz direction, w cos(inner half-angle)
uniform vec4 u_spotColorOuter[4]; // rgb premultiplied, w cos(outer half-angle)
uniform float u_spotShadowSlot[4]; // -1 none, else 0/1
uniform mat4 u_spotShadowMat[2];
uniform sampler2D u_spotShadow0;
uniform sampler2D u_spotShadow1;
CLIP_VARYING

const vec2 kPoisson[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725),
    vec2(-0.094184101, -0.92938870), vec2(0.34495938, 0.29387760),
    vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
    vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590),
    vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790));

float shadowSample(int layer, vec2 uv)
{
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 1.0;
    return texture(u_shadowMap, vec3(uv, float(layer))).r;
}

float shadowBias(int layer, float baseBias, float slopeBias)
{
    float ndl = max(dot(normalize(v_normal), normalize(-u_lightDir)), 0.0);
    return (baseBias + slopeBias * (1.0 - ndl)) * (1.0 + float(layer) * 0.2);
}

// near cascades: 16-tap Poisson disk
float shadowPoisson(int layer, vec3 p)
{
    float bias = shadowBias(layer, 0.0005, 0.0006);
    vec2 texel = 1.0 / u_shadowMapSize;
    float occ = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        float d = shadowSample(layer, p.xy + kPoisson[i] * texel * 1.4);
        occ += (p.z - bias) > d ? 1.0 : 0.0;
    }
    return occ / 16.0;
}

// far cascades: 5x5 grid PCF
float shadowGrid(int layer, vec3 p)
{
    float bias = shadowBias(layer, 0.0008, 0.0006);
    vec2 texel = 1.0 / u_shadowMapSize;
    float occ = 0.0;
    for (int x = -2; x <= 2; ++x)
        for (int y = -2; y <= 2; ++y)
            occ += (p.z - bias) > shadowSample(layer, p.xy + vec2(x, y) * texel) ? 1.0 : 0.0;
    return occ / 25.0;
}

// 0 = fully lit, 1 = fully shadowed. `clipped` reports whether the
// receiver point fell outside this cascade's own light-space box (a HARD
// snap to fully-lit, no falloff — a bug distinct from per-pixel bias: no
// amount of shadow-bias tuning fixes a point being outside the frustum
// entirely) — for u_debugShadowClip's visualization only, harmless to
// ignore otherwise.
float shadowOcclusion(int layer, out bool clipped)
{
    vec3 offsetPos = v_worldPos + normalize(v_normal) * (u_shadowNormalBias * (1.0 + float(layer)));
    vec4 lp = u_lightViewProj[layer] * vec4(offsetPos, 1.0);
    vec3 p = lp.xyz / lp.w * 0.5 + 0.5;

    if (p.z < 0.0 || p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0)
    {
        clipped = true;
        return 0.0;
    }
    clipped = false;

    if (layer <= 1) return shadowPoisson(layer, p);
    return shadowGrid(layer, p);
}

// point-light shadow: linear-distance cubemap, 20-direction disk PCF
const vec3 kCubeDirs[20] = vec3[](
    vec3(1, 1, 1), vec3(1, -1, 1), vec3(-1, -1, 1), vec3(-1, 1, 1),
    vec3(1, 1, -1), vec3(1, -1, -1), vec3(-1, -1, -1), vec3(-1, 1, -1),
    vec3(1, 1, 0), vec3(1, -1, 0), vec3(-1, -1, 0), vec3(-1, 1, 0),
    vec3(1, 0, 1), vec3(-1, 0, 1), vec3(1, 0, -1), vec3(-1, 0, -1),
    vec3(0, 1, 1), vec3(0, -1, 1), vec3(0, -1, -1), vec3(0, 1, -1));

float pointCubeSample(int slot, vec3 dir)
{
    if (slot == 0) return texture(u_pointShadow0, dir).r;
    return texture(u_pointShadow1, dir).r;
}

// 1 = lit, 0 = shadowed.
float pointShadowFactor(int slot, vec3 fragToLightRay, float range)
{
    float dist = length(fragToLightRay);
    float currentDepth = dist / range;

    vec3 L = normalize(fragToLightRay);
    float ndl = max(dot(normalize(v_normal), L), 0.0);
    float bias = (0.01 + 0.04 * (1.0 - ndl)) / range;

    float diskRadius = (1.0 + 1.0 / range) * 0.04;
    float shadowFactor = 0.0;

    for (int i = 0; i < 20; ++i)
    {
        float mapDepth = pointCubeSample(slot, kCubeDirs[i] * diskRadius - fragToLightRay);
        shadowFactor += (currentDepth - bias) > mapDepth ? 0.0 : 1.0;
    }

    return shadowFactor / 20.0;
}

float spotMapSample(int slot, vec2 uv)
{
    if (slot == 0) return texture(u_spotShadow0, uv).r;
    return texture(u_spotShadow1, uv).r;
}

// 1 = lit, 0 = shadowed.
float spotShadowFactor(int slot, vec3 worldPos)
{
    vec4 lp = u_spotShadowMat[slot] * vec4(worldPos, 1.0);
    vec3 p = lp.xyz / lp.w * 0.5 + 0.5;
    float bias = 0.002;

    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) return 1.0;
    if (p.z > 1.0 || p.z < 0.0) return 1.0;

    float compare = p.z - bias;

    vec2 texelSize =
        vec2(slot == 0 ? textureSize(u_spotShadow0, 0) : textureSize(u_spotShadow1, 0));
    vec2 texelSizeInv = 1.0 / texelSize;

    float s = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            s += step(compare, spotMapSample(slot, p.xy + vec2(x, y) * texelSizeInv));
    return s / 9.0;
}

void main()
{
    CLIP_APPLY;

    vec3 albedo = texture(u_diffuse, v_uv).rgb * u_baseColor;
    albedo *= texture(u_detail, v_uv * u_detailScale).rgb * 2.0;

    int layer = 0;
    float occlusion = 0.0;
    bool shadowClipped = false;

    if (u_cascadeCount > 0)
    {
        layer = u_cascadeCount - 1;
        for (int i = 0; i < u_cascadeCount; ++i)
        {
            if (v_viewDepth < u_splits[i])
            {
                layer = i;
                break;
            }
        }

        bool clipped0;
        float shadow0 = shadowOcclusion(layer, clipped0);
        shadowClipped = clipped0;

        if (layer < u_cascadeCount - 1)
        {
            float cascadeNear = (layer == 0) ? 0.0 : u_splits[layer - 1];
            float cascadeFar = u_splits[layer];
            float blendStart = mix(cascadeNear, cascadeFar, 0.85);
            float blend = smoothstep(blendStart, cascadeFar, v_viewDepth);

            if (blend > 0.001)
            {
                bool clipped1;
                float shadow1 = shadowOcclusion(layer + 1, clipped1);
                occlusion = mix(shadow0, shadow1, blend);
                shadowClipped = clipped0 || clipped1;
            }
            else
                occlusion = shadow0;
        }
        else
        {
            occlusion = shadow0;
        }
    }

    // debug modes (SceneRenderer::set_debug_shadow_clip): 1 = magenta
    // wherever the receiver fell outside its cascade's own light-space box
    // (see shadowOcclusion's early-out — bias/offset tuning can't fix
    // that, the point isn't tested against the shadow map at all there);
    // 2 = raw computed `occlusion` as grayscale EVERYWHERE, bypassing
    // normal lighting entirely — shows whether the shadow test itself is
    // genuinely returning "not occluded" at a suspect line (a gap in what
    // got rasterized into the depth map, e.g. a missing/degenerate caster
    // triangle) versus the line being introduced somewhere later in the
    // lighting math.
    if (u_debugShadowClip == 1 && shadowClipped)
    {
        OutColor = vec4(1.0, 0.0, 1.0, 1.0);
        OutNormal = vec4(normalize(v_normalView), 0.0);
        return;
    }
    if (u_debugShadowClip == 2)
    {
        OutColor = vec4(vec3(occlusion), 1.0);
        OutNormal = vec4(normalize(v_normalView), 0.0);
        return;
    }

    vec3 n = normalize(v_normal);
    vec3 toLight = normalize(-u_lightDir);
    float diffuse = max(dot(n, toLight), 0.0);
    vec3 viewDir = normalize(u_cameraPos - v_worldPos);
    float spec = pow(max(dot(n, normalize(toLight + viewDir)), 0.0), u_specular.y) * u_specular.x;

    float lit = 1.0 - occlusion;
    vec3 color = albedo * (u_ambient + (1.0 - u_ambient) * diffuse * lit) + vec3(spec * lit);

    // ── local lights ──
    for (int i = 0; i < u_pointCount; ++i)
    {
        vec3 toL = u_pointPosRange[i].xyz - v_worldPos;
        float dist = length(toL);
        float range = u_pointPosRange[i].w;
        if (dist >= range || dist <= 0.0001) continue;

        float att = clamp(1.0 - pow(dist / range, 4.0), 0.0, 1.0);
        att = att * att / (dist * dist + 1.0);

        vec3 L = toL / dist;
        float ndl = max(dot(n, L), 0.0);
        if (ndl <= 0.0 || att <= 0.0) continue;

        float sh = 1.0;
        int slot = int(u_pointColor[i].w);
        if (slot >= 0) sh = pointShadowFactor(slot, toL, range);

        float sp = pow(max(dot(n, normalize(L + viewDir)), 0.0), u_specular.y) * u_specular.x;
        color += u_pointColor[i].rgb * (albedo * ndl + vec3(sp)) * att * sh;
    }

    for (int i = 0; i < u_spotCount; ++i)
    {
        vec3 toL = u_spotPosRange[i].xyz - v_worldPos;
        float dist = length(toL);
        float range = u_spotPosRange[i].w;
        if (dist >= range || dist <= 0.0001) continue;

        vec3 L = toL / dist;

        float cosAng = dot(L, -normalize(u_spotDirInner[i].xyz));
        float cone = clamp((cosAng - u_spotColorOuter[i].w) /
                               max(u_spotDirInner[i].w - u_spotColorOuter[i].w, 0.0001),
                           0.0, 1.0);
        cone *= cone;
        if (cone <= 0.0) continue;

        float att = clamp(1.0 - pow(dist / range, 4.0), 0.0, 1.0);
        att = att * att / (dist * dist + 1.0);

        float ndl = max(dot(n, L), 0.0);
        if (ndl <= 0.0 || att <= 0.0) continue;

        float sh = 1.0;
        int slot = int(u_spotShadowSlot[i]);
        if (slot >= 0) sh = spotShadowFactor(slot, v_worldPos);

        float sp = pow(max(dot(n, normalize(L + viewDir)), 0.0), u_specular.y) * u_specular.x;
        color += u_spotColorOuter[i].rgb * (albedo * ndl + vec3(sp)) * att * cone * sh;
    }

    color = mix(color, albedo, u_unlit);

    if (u_showCascades != 0 && u_cascadeCount > 0)
    {
        const vec3 kTint[4] = vec3[](
            vec3(1.0, 0.6, 0.6),
            vec3(0.6, 1.0, 0.6),
            vec3(0.6, 0.6, 1.0),
            vec3(1.0, 1.0, 0.6));
        color *= kTint[layer];
    }

    OutColor = vec4(color, 1.0);
    OutNormal = vec4(normalize(v_normalView), 0.0);
}
)";

// ── PBR (metallic/roughness) forward shader: normal-mapped Cook-Torrance
// direct lighting against the sun, reusing kFwdFS's own CSM shadow code
// verbatim (copied, not shared — a separate shader program can't #include
// another one's GLSL). Sun-only: no point/spot lights in this pass, see
// PBRMaterial.hpp's doc comment. ──
static const char* kPbrVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_tangent;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform mat4 u_view;
uniform vec4 u_clipPlane;
out vec3 v_normal;
out vec3 v_normalView; // SSAO G-buffer (COLOR1), same convention as kFwdVS
out vec3 v_tangent;
out float v_tangentSign; // a_tangent.w, handedness for B = cross(N,T) * sign
out vec2 v_uv;
out vec3 v_worldPos;
out float v_viewDepth;
CLIP_VARYING
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * a_normal);
    v_normalView = normalize(mat3(u_view) * v_normal);
    v_tangent = normalize(mat3(u_model) * a_tangent.xyz);
    v_tangentSign = a_tangent.w;
    v_uv = a_uv;
    v_viewDepth = -(u_view * worldPos).z;
    CLIP_SETUP(dot(worldPos, u_clipPlane));
    gl_Position = u_viewProj * worldPos;
}
)";

static const char* kPbrFS = R"(
in vec3 v_normal;
in vec3 v_normalView;
in vec3 v_tangent;
in float v_tangentSign;
in vec2 v_uv;
in vec3 v_worldPos;
in float v_viewDepth;
layout(location = 0) out vec4 OutColor;
layout(location = 1) out vec4 OutNormal;

uniform vec3 u_baseColor;
uniform sampler2D u_albedo;
uniform sampler2D u_normalMap; // tangent-space, flat (0.5,0.5,1) when unbound
uniform float u_metallic;
uniform float u_roughness;
uniform vec3 u_lightDir;
uniform vec3 u_ambient;
uniform vec3 u_cameraPos;
uniform vec4 u_clipPlane;

// ── CSM shadows — copied verbatim from kFwdFS, see its comment for the
// bias/cascade-blend rationale; kept identical so this demo's shadows
// match the Blinn-Phong Sponza demo's exactly ──
uniform sampler2DArray u_shadowMap;
uniform mat4 u_lightViewProj[4];
uniform float u_splits[4];
uniform int u_cascadeCount;
uniform vec2 u_shadowMapSize;
uniform float u_shadowNormalBias;
CLIP_VARYING

const vec2 kPoisson[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725),
    vec2(-0.094184101, -0.92938870), vec2(0.34495938, 0.29387760),
    vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
    vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590),
    vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790));

float shadowSample(int layer, vec2 uv)
{
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) return 1.0;
    return texture(u_shadowMap, vec3(uv, float(layer))).r;
}

float shadowBias(int layer, float baseBias, float slopeBias)
{
    float ndl = max(dot(normalize(v_normal), normalize(-u_lightDir)), 0.0);
    return (baseBias + slopeBias * (1.0 - ndl)) * (1.0 + float(layer) * 0.2);
}

float shadowPoisson(int layer, vec3 p)
{
    float bias = shadowBias(layer, 0.0005, 0.0006);
    vec2 texel = 1.0 / u_shadowMapSize;
    float occ = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        float d = shadowSample(layer, p.xy + kPoisson[i] * texel * 1.4);
        occ += (p.z - bias) > d ? 1.0 : 0.0;
    }
    return occ / 16.0;
}

float shadowGrid(int layer, vec3 p)
{
    float bias = shadowBias(layer, 0.0008, 0.0006);
    vec2 texel = 1.0 / u_shadowMapSize;
    float occ = 0.0;
    for (int x = -2; x <= 2; ++x)
        for (int y = -2; y <= 2; ++y)
            occ += (p.z - bias) > shadowSample(layer, p.xy + vec2(x, y) * texel) ? 1.0 : 0.0;
    return occ / 25.0;
}

float shadowOcclusion(int layer, out bool clipped)
{
    vec3 offsetPos = v_worldPos + normalize(v_normal) * (u_shadowNormalBias * (1.0 + float(layer)));
    vec4 lp = u_lightViewProj[layer] * vec4(offsetPos, 1.0);
    vec3 p = lp.xyz / lp.w * 0.5 + 0.5;

    if (p.z < 0.0 || p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0)
    {
        clipped = true;
        return 0.0;
    }
    clipped = false;

    if (layer <= 1) return shadowPoisson(layer, p);
    return shadowGrid(layer, p);
}

// ── Cook-Torrance direct lighting (GGX distribution, Smith geometry,
// Schlick fresnel) — metallic/roughness workflow ──
float DistributionGGX(vec3 N, vec3 H, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    return a2 / (3.14159265 * denom * denom + 1e-5);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float GeometrySmith(float NdotV, float NdotL, float roughness)
{
    return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void main()
{
    CLIP_APPLY;

    vec4 albedoTex = texture(u_albedo, v_uv);
    vec3 albedo = albedoTex.rgb * u_baseColor;

    vec3 N = normalize(v_normal);
    vec3 T = normalize(v_tangent - N * dot(N, v_tangent)); // re-orthogonalize (Gram-Schmidt)
    vec3 B = cross(N, T) * v_tangentSign;
    mat3 TBN = mat3(T, B, N);
    vec3 nmap = texture(u_normalMap, v_uv).xyz * 2.0 - 1.0;
    N = normalize(TBN * nmap);

    int layer = 0;
    float occlusion = 0.0;
    if (u_cascadeCount > 0)
    {
        layer = u_cascadeCount - 1;
        for (int i = 0; i < u_cascadeCount; ++i)
        {
            if (v_viewDepth < u_splits[i])
            {
                layer = i;
                break;
            }
        }

        bool clipped0;
        float shadow0 = shadowOcclusion(layer, clipped0);

        if (layer < u_cascadeCount - 1)
        {
            float cascadeNear = (layer == 0) ? 0.0 : u_splits[layer - 1];
            float cascadeFar = u_splits[layer];
            float blendStart = mix(cascadeNear, cascadeFar, 0.85);
            float blend = smoothstep(blendStart, cascadeFar, v_viewDepth);

            if (blend > 0.001)
            {
                bool clipped1;
                float shadow1 = shadowOcclusion(layer + 1, clipped1);
                occlusion = mix(shadow0, shadow1, blend);
            }
            else
                occlusion = shadow0;
        }
        else
            occlusion = shadow0;
    }
    float shadowFactor = 1.0 - occlusion;

    vec3 V = normalize(u_cameraPos - v_worldPos);
    vec3 L = normalize(-u_lightDir);
    vec3 H = normalize(V + L);

    float NdotV = max(dot(N, V), 0.0001);
    float NdotL = max(dot(N, L), 0.0);

    vec3 F0 = mix(vec3(0.04), albedo, u_metallic);
    float NDF = DistributionGGX(N, H, u_roughness);
    float G = GeometrySmith(NdotV, NdotL, u_roughness);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 numerator = NDF * G * F;
    float denom = 4.0 * NdotV * NdotL + 1e-4;
    vec3 specular = numerator / denom;

    vec3 kS = F;
    vec3 kD = (vec3(1.0) - kS) * (1.0 - u_metallic);

    vec3 direct = (kD * albedo / 3.14159265 + specular) * NdotL * shadowFactor;
    vec3 ambient = u_ambient * albedo;

    OutColor = vec4(ambient + direct, albedoTex.a);
    OutNormal = vec4(normalize(v_normalView), 0.0);
}
)";

// ── shadow depth pass: geometry into one cascade layer, no color ──
static const char* kDepthVS = R"(
layout(location = 0) in vec3 a_position;
uniform mat4 u_lightMVP;
void main()
{
    gl_Position = u_lightMVP * vec4(a_position, 1.0);
}
)";

static const char* kDepthFS = R"(
void main()
{
}
)";

// skinned depth pass: same 4-bone skin as kSkinnedVS, position only —
// characters cast CSM shadows like everything else
static const char* kSkinnedDepthVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 4) in vec4 a_boneIds;
layout(location = 5) in vec4 a_weights;
uniform mat4 u_lightMVP;
uniform mat4 u_bones[80];
void main()
{
    mat4 skin = u_bones[int(a_boneIds.x)] * a_weights.x +
                u_bones[int(a_boneIds.y)] * a_weights.y +
                u_bones[int(a_boneIds.z)] * a_weights.z +
                u_bones[int(a_boneIds.w)] * a_weights.w;
    gl_Position = u_lightMVP * (skin * vec4(a_position, 1.0));
}
)";

// ── point-light depth pass: one cube face per view, the depth value is the
// LINEAR distance to the light divided by its range (what the forward pass
// compares against) ──
static const char* kPointDepthVS = R"(
layout(location = 0) in vec3 a_position;
uniform mat4 u_model;
uniform mat4 u_lightVP;
out vec3 v_worldPos;
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    gl_Position = u_lightVP * worldPos;
}
)";

static const char* kPointDepthFS = R"(
in vec3 v_worldPos;
uniform vec3 u_lightPos;
uniform float u_range;
void main()
{
    gl_FragDepth = length(v_worldPos - u_lightPos) / u_range;
}
)";

// ── water surface shader: projective reflection/refraction + fresnel ──
static const char* kWaterVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform float u_tiling;
out vec4 v_clip;
out vec2 v_uv;
out vec3 v_world;
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_world = worldPos.xyz;
    v_uv = a_uv * u_tiling;
    v_clip = u_viewProj * worldPos;
    gl_Position = v_clip;
}
)";

static const char* kWaterFS = R"(
in vec4 v_clip;
in vec2 v_uv;
in vec3 v_world;
out vec4 OutColor;
uniform sampler2D u_reflection;
uniform sampler2D u_refraction;
uniform sampler2D u_refractionDepth;
uniform vec3 u_cameraPos;
uniform vec3 u_lightDir;
uniform vec3 u_waterColor;
uniform float u_time;
uniform float u_distortion;
uniform float u_colorMix;
uniform vec2 u_camPlanes; // near, far — to linearize depth

float linearDepth(float d)
{
    float z = d * 2.0 - 1.0;
    return 2.0 * u_camPlanes.x * u_camPlanes.y /
           (u_camPlanes.y + u_camPlanes.x - z * (u_camPlanes.y - u_camPlanes.x));
}

void main()
{
    vec2 ndc = (v_clip.xy / v_clip.w) * 0.5 + 0.5;

    // per-pixel water depth: distance from the surface down to whatever the
    // refraction view saw at this pixel
    float floorDist = linearDepth(texture(u_refractionDepth, ndc).r);
    float waterDist = linearDepth(gl_FragCoord.z);
    float waterDepth = floorDist - waterDist;
    // shoreline factor: 0 right at the shore, 1 in open water
    float soft = clamp(waterDepth / 1.5, 0.0, 1.0);

    // procedural dudv: two scrolling wave fields, calmed near the shore
    float t = u_time;
    vec2 d1 = vec2(sin(v_uv.y * 12.3 + t * 4.0), cos(v_uv.x * 11.7 + t * 3.4));
    vec2 d2 = vec2(sin((v_uv.x + v_uv.y) * 9.1 - t * 2.7),
                   cos((v_uv.y - v_uv.x) * 10.3 + t * 3.9));
    vec2 distortion = (d1 + d2) * 0.25 * u_distortion * soft;

    vec2 reflUV = clamp(vec2(ndc.x, 1.0 - ndc.y) + distortion, 0.001, 0.999);
    vec2 refrUV = clamp(ndc + distortion, 0.001, 0.999);
    vec3 refl = texture(u_reflection, reflUV).rgb;
    vec3 refr = texture(u_refraction, refrUV).rgb;

    // fresnel: looking straight down favors refraction, grazing favors reflection
    vec3 viewDir = normalize(u_cameraPos - v_world);
    float fresnel = pow(clamp(dot(viewDir, vec3(0.0, 1.0, 0.0)), 0.0, 1.0), 0.7);

    vec3 color = mix(refl, refr, fresnel);
    // tint grows with depth: shallow water stays clear, deep water murks up
    float murk = clamp(u_colorMix + waterDepth * 0.02, 0.0, 0.75);
    color = mix(color, u_waterColor, murk);

    // sun glint from the distorted surface normal, faded out at the shore
    vec3 n = normalize(vec3(distortion.x * 8.0, 1.0, distortion.y * 8.0));
    vec3 h = normalize(viewDir - u_lightDir);
    color += vec3(0.5 * pow(max(dot(n, h), 0.0), 120.0) * soft);

    // soft edge: the surface fades to nothing where it meets the terrain
    OutColor = vec4(color, clamp(waterDepth / 0.9, 0.0, 1.0));
}
)";

// ── mirror: reflection-only half of the water technique above — no
// refraction, no distortion, a flat still surface. Fresnel still drives the
// blend: full reflection at grazing angles, u_tint shows through more
// looking straight down/on (a real mirror stays ~reflective at all angles;
// this reads more like glass/polished stone, which is usually what looks
// good in-game). ──
static const char* kMirrorVS = R"(
layout(location = 0) in vec3 a_position;
uniform mat4 u_model;
uniform mat4 u_viewProj;
out vec4 v_clip;
out vec3 v_world;
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_world = worldPos.xyz;
    v_clip = u_viewProj * worldPos;
    gl_Position = v_clip;
}
)";

static const char* kMirrorFS = R"(
in vec4 v_clip;
in vec3 v_world;
out vec4 OutColor;
uniform sampler2D u_reflection;
uniform vec3 u_cameraPos;
uniform vec3 u_tint;
uniform float u_reflectivity;
uniform vec3 u_normal; // mirror's plane normal, world space — arbitrary orientation

void main()
{
    vec2 ndc = (v_clip.xy / v_clip.w) * 0.5 + 0.5;
    vec2 reflUV = vec2(ndc.x, 1.0 - ndc.y);
    vec3 refl = texture(u_reflection, reflUV).rgb;

    vec3 viewDir = normalize(u_cameraPos - v_world);
    float fresnel = pow(clamp(dot(viewDir, u_normal), 0.0, 1.0), 0.7);
    float mixAmt = clamp(u_reflectivity + (1.0 - u_reflectivity) * (1.0 - fresnel), 0.0, 1.0);
    vec3 color = mix(refl, u_tint, mixAmt);

    OutColor = vec4(color, 1.0);
}
)";

// ── reflective mesh: samples a live per-instance environment cubemap
// (ReflectiveMeshInstance — 6 faces of the scene captured around the
// object's own position each frame, see SceneRenderer::draw_reflective)
// instead of a flat mirror's single planar reflection texture, since a
// curved surface's reflection vector varies per-fragment with its own
// normal, not just the view angle. Same attribute layout as kFwdVS. ──
static const char* kReflectiveVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_model;
uniform mat4 u_viewProj;
out vec3 v_normal;
out vec3 v_worldPos;
out vec2 v_uv;
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * a_normal);
    v_uv = a_uv;
    gl_Position = u_viewProj * worldPos;
}
)";

static const char* kReflectiveFS = R"(
in vec3 v_normal;
in vec3 v_worldPos;
in vec2 v_uv;
out vec4 OutColor;
uniform samplerCube u_envMap;
uniform sampler2D u_diffuse;
uniform vec3 u_baseColor;
uniform vec3 u_cameraPos;
uniform float u_reflectivity; // 0 = plain albedo, 1 = pure mirror-chrome

void main()
{
    vec3 albedo = texture(u_diffuse, v_uv).rgb * u_baseColor;
    vec3 n = normalize(v_normal);
    vec3 viewDir = normalize(v_worldPos - u_cameraPos);
    vec3 refl = texture(u_envMap, reflect(viewDir, n)).rgb;
    OutColor = vec4(mix(albedo, refl, u_reflectivity), 1.0);
}
)";

// ── tonemap: HDR buffer -> screen. Filmic curve normalized at a white
// point of 11.2; highlights roll off smoothly instead of clipping. No
// gamma term: the lighting above is authored in display space. ──
static const char* kTonemapFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_hdr;
uniform float u_exposure;

vec3 filmic(vec3 x)
{
    const float A = 0.22, B = 0.30, C = 0.10, D = 0.20, E = 0.01, F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}

void main()
{
    vec3 hdr = texture(u_hdr, v_uv).rgb * u_exposure;
    vec3 mapped = max(filmic(hdr), vec3(0.0)) / max(filmic(vec3(11.2)), vec3(1e-4));
    OutColor = vec4(mapped, 1.0);
}
)";

// ── SSAO: classic hemisphere-kernel ambient occlusion. Normals come from
// the forward/skinned pass's G-buffer (u_gnormal, COLOR1 of the HDR
// target, view-space) when available — real per-vertex normals, not
// reconstructed ones. Depth-derivative reconstruction (screen-space
// derivatives of the depth buffer) is kept as a fallback for pixels no
// forward pass wrote to (terrain/BSP/water, or when the demo doesn't need
// the G-buffer): it's cheap but goes noisy at distance/grazing angles once
// depth precision compresses, which is why it existed alone originally and
// why it's now second choice. Runs before godrays (AO darkens surface
// shading, godrays add atmospheric light on top — shouldn't be dimmed by
// it). ──
static const char* kSSAO_FS = R"(
in vec2 v_uv;
out vec4 OutColor; // R8 target — only .r is read back
uniform sampler2D u_depth;
uniform sampler2D u_gnormal; // view-space, RGB16F, zero vector = "not written"
uniform sampler2D u_noise;
uniform mat4 u_proj;
uniform mat4 u_invProj;
uniform vec2 u_noiseScale; // screen size / noise tile size (4x4)
uniform float u_radius;
uniform float u_bias;
uniform float u_strength;
uniform vec3 u_kernel[24];

vec3 viewPosFromDepth(vec2 uv, float depth)
{
    vec4 clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 p = u_invProj * clip;
    return p.xyz / p.w;
}

void main()
{
    float depth = texture(u_depth, v_uv).r;
    // far plane / sky — no geometry, nothing to occlude. Depth-derived
    // normals blow up here (huge view-space Z, wild derivatives at the
    // horizon), which without this guard darkens the sky itself.
    if (depth >= 0.9999)
    {
        OutColor = vec4(1.0, 0.0, 0.0, 1.0);
        return;
    }
    vec3 viewPos = viewPosFromDepth(v_uv, depth);

    vec3 gNormal = texture(u_gnormal, v_uv).rgb;
    vec3 normal = dot(gNormal, gNormal) > 0.01
                      ? normalize(gNormal)
                      : normalize(cross(dFdy(viewPos), dFdx(viewPos)));

    vec3 randomVec = normalize(vec3(texture(u_noise, v_uv * u_noiseScale).xy * 2.0 - 1.0, 0.0));
    vec3 tangent = normalize(randomVec - normal * dot(randomVec, normal));
    vec3 bitangent = cross(normal, tangent);
    mat3 TBN = mat3(tangent, bitangent, normal);

    float occlusion = 0.0;
    for (int i = 0; i < 24; ++i)
    {
        vec3 samplePos = viewPos + (TBN * u_kernel[i]) * u_radius;

        vec4 offset = u_proj * vec4(samplePos, 1.0);
        offset.xyz /= offset.w;
        offset.xyz = offset.xyz * 0.5 + 0.5;

        float sampleDepth = texture(u_depth, offset.xy).r;
        float sampleViewZ = viewPosFromDepth(offset.xy, sampleDepth).z;

        float rangeCheck =
            smoothstep(0.0, 1.0, u_radius / max(abs(viewPos.z - sampleViewZ), 1e-4));
        occlusion += (sampleViewZ >= samplePos.z + u_bias ? 1.0 : 0.0) * rangeCheck;
    }
    occlusion = 1.0 - (occlusion / 24.0);
    OutColor = vec4(pow(occlusion, u_strength), 0.0, 0.0, 1.0);
}
)";

// blur (4x4 box) the raw AO pass and multiply it straight into the current
// post color — folds "denoise" and "composite" into one pass.
static const char* kSSAOBlurFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_ssao;
uniform sampler2D u_color;
uniform vec2 u_texelSize; // 1/width, 1/height of the ssao texture

void main()
{
    // matches the 8x8 noise tile — the blur radius has to cover a full tile
    // period or the tiling pattern survives as visible banding
    float result = 0.0;
    for (int x = -4; x < 4; ++x)
        for (int y = -4; y < 4; ++y)
            result += texture(u_ssao, v_uv + vec2(float(x), float(y)) * u_texelSize).r;
    result /= 64.0;

    vec3 color = texture(u_color, v_uv).rgb;
    OutColor = vec4(color * result, 1.0);
}
)";

// ── bloom: bright-pass extract, downsample through a small mip chain,
// separable gaussian blur (one horizontal pass, one vertical pass —
// kBloomBlurFS is reused for both, the direction is baked into u_texelSize
// by the caller) at each level, then upsample-add the chain back together
// and additively composite onto the full-res color chain. Downsampling
// before blurring is what gives a wide soft halo instead of a thin fuzzy
// edge: the same handful of blur taps covers proportionally more of the
// image at each smaller level, and every upsample (kBloomUpsampleFS
// sampling a smaller texture at a bigger level's UVs) gets its extra
// softness for free from the hardware's bilinear filter. ──
static const char* kBloomExtractFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_hdr;
uniform float u_threshold;
uniform float u_exposure; // same exposure the tonemap applies — the
                          // threshold is meant to mean "bright on screen",
                          // and this buffer is still pre-exposure raw HDR

void main()
{
    vec3 c = texture(u_hdr, v_uv).rgb * u_exposure;
    // threshold on the brightest channel, not a per-channel subtract: the
    // latter favors colors with more than one bright channel (yellow =
    // R+G both near-saturated) over equally-bright single-channel colors
    // (a pure red/blue at the same peak value), which read as "some colors
    // just don't bloom". Scaling the whole color by how far its peak
    // channel clears the threshold keeps the hue and treats every color
    // the same by how bright it actually looks.
    float peak = max(c.r, max(c.g, c.b));
    float contribution = peak > 1e-5 ? max(peak - u_threshold, 0.0) / peak : 0.0;
    OutColor = vec4(c * contribution, 1.0);
}
)";

static const char* kBloomBlurFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_tex;
uniform vec2 u_texelSize; // blur direction baked in: (1/w,0) or (0,1/h)

void main()
{
    const float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 result = texture(u_tex, v_uv).rgb * w[0];
    for (int i = 1; i < 5; ++i)
    {
        vec2 off = u_texelSize * float(i);
        result += texture(u_tex, v_uv + off).rgb * w[i];
        result += texture(u_tex, v_uv - off).rgb * w[i];
    }
    OutColor = vec4(result, 1.0);
}
)";

// plain box-filtered downsample: dest is half the source's size, so a
// single bilinear sample at the dest UV already averages a 2x2 source
// block — cheap and good enough once the source is itself already blurred
// or a bright-pass result (no fine detail left to alias against).
static const char* kBloomDownsampleFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_src;

void main()
{
    OutColor = vec4(texture(u_src, v_uv).rgb, 1.0);
}
)";

// adds a smaller (already blurred) mip level on top of a bigger one — the
// smaller texture sampled at the bigger level's UVs is a free bilinear
// upsample, no separate upsample filter needed at this resolution.
static const char* kBloomUpsampleFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_big;
uniform sampler2D u_small;

void main()
{
    OutColor = vec4(texture(u_big, v_uv).rgb + texture(u_small, v_uv).rgb, 1.0);
}
)";

static const char* kBloomCompositeFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_color;
uniform sampler2D u_bloom;
uniform float u_intensity;

void main()
{
    vec3 color = texture(u_color, v_uv).rgb;
    vec3 bloom = texture(u_bloom, v_uv).rgb;
    OutColor = vec4(color + bloom * u_intensity, 1.0);
}
)";

// ── volumetric god rays: march from the camera toward each pixel, sampling
// the LAST shadow cascade at every step — steps the sun can reach add
// in-scattered light, weighted by a Henyey-Greenstein phase function (bright
// halo toward the sun). Runs on the HDR buffer before tonemapping. ──
static const char* kGodrayFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_hdr;
uniform sampler2D u_depth;
uniform sampler2DArray u_shadowMap;
uniform mat4 u_lightMat;   // last cascade's light matrix
uniform float u_lastLayer; // last cascade index
uniform mat4 u_invViewProj;
uniform vec3 u_cameraPos;
uniform vec3 u_lightDir; // direction the light travels
uniform vec3 u_lightColor;
uniform vec4 u_params; // x maxSteps, y sampleStep, z stepIncrement, w maxDistance
uniform float u_asymmetry;

float rayShadow(vec3 pos)
{
    vec4 lp = u_lightMat * vec4(pos, 1.0);
    vec3 p = lp.xyz / lp.w * 0.5 + 0.5;
    // outside the cascade = open air = lit (0.0 here paints dark bands
    // across the sky wherever the march leaves the map)
    if (p.x < 0.001 || p.x > 0.999 || p.y < 0.001 || p.y > 0.999) return 1.0;
    float d = texture(u_shadowMap, vec3(p.xy, u_lastLayer)).r;
    return (p.z - 0.002) > d ? 0.0 : 1.0;
}

float phaseHG(float cosTheta)
{
    float g = u_asymmetry;
    float denom = 1.0 + g * g + 2.0 * g * cosTheta;
    return (1.0 / 12.5663706) * (1.0 - g * g) / (denom * sqrt(denom));
}

float noise12(vec2 p)
{
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

void main()
{
    vec3 color = texture(u_hdr, v_uv).rgb;
    float depth = texture(u_depth, v_uv).r;
    vec4 world = u_invViewProj * vec4(v_uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    world.xyz /= world.w;
    vec3 camToFrag = world.xyz - u_cameraPos;
    float fragDist = length(camToFrag);
    vec3 dir = camToFrag / fragDist;

    // per-pixel jitter hides the stepping at low sample counts
    float jitter = noise12(v_uv) * 0.6;
    float illum = 0.0;
    float steps = 0.0;
    float stp = u_params.y;
    float traveled = 0.0;
    for (float i = 0.0; i < u_params.x; i += 1.0)
    {
        traveled = stp * (i + jitter);
        if (fragDist <= traveled) break;
        stp *= u_params.z;
        illum += rayShadow(u_cameraPos + dir * traveled);
        steps += 1.0;
    }
    if (steps > 0.0) illum /= steps;
    illum *= clamp(traveled / u_params.w, 0.0, 1.0);
    illum = clamp(illum, 0.0, 0.7);

    float scattering = max(phaseHG(dot(dir, u_lightDir)), 0.0001);
    OutColor = vec4(mix(color, u_lightColor * scattering, illum), 1.0);
}
)";

// ── ocean surface   four Gerstner
// waves displace a dense grid in the vertex stage; the fragment stage
// perturbs the reflection/refraction views with a bump map and layers
// shore/crest foam on top. Kept verbatim apart from the version/precision
// lines (supplied by ShaderHeader) and the uv attribute location. ──
static const char* kOceanVS = R"(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 3) in vec2 aTexCoord; // coregl mesh layout: 2 = tangent, 3 = uv


out vec4 ClipSpace;
out vec2 TexCoord;
out vec3 ToCameraVector;
out vec3 WorldPos;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform vec3 cameraPos;

uniform float u_time;
uniform float u_waveLength;
uniform float u_windForce;
uniform vec2  u_windDirection;
uniform float u_waveHeight;
uniform float u_waveSpeed;

uniform int u_numWaves;
uniform vec4 u_wave1; // (directionX, directionY, steepness, wavelength)
uniform vec4 u_wave2;
uniform vec4 u_wave3;
uniform vec4 u_wave4;

out vec2 v_bumpMapTexCoord;
out vec2 v_mapTexCoord;
out vec3 v_normal;



const float PI = 3.14159265359;

 
vec3 GerstnerWave(vec2 position, vec2 direction, float steepness, float wavelength, float time)
{
    float k = 2.0 * PI / wavelength; // Wave number
    float c = sqrt(9.8 / k); // Wave speed (física real!)
    vec2 d = normalize(direction);
    float f = k * (dot(d, position) - c * time);
    float a = steepness / k;
    
    // Deslocamento da onda
    return vec3(
        d.x * a * cos(f),           // X displacement
        a * sin(f),                 // Y displacement (altura)
        d.y * a * cos(f)            // Z displacement
    );
}

 
vec3 GerstnerWaveNormal(vec2 position, vec2 direction, float steepness, float wavelength, float time)
{
    float k = 2.0 * PI / wavelength;
    float c = sqrt(9.8 / k);
    vec2 d = normalize(direction);
    float f = k * (dot(d, position) - c * time);
    float a = steepness / k;
    
    // Derivadas para calcular normal
    float dx = -d.x * d.x * steepness * sin(f);
    float dy = steepness * cos(f);
    float dz = -d.x * d.y * steepness * sin(f);
    
    return vec3(-dx, 1.0, -dz);
}

 

    
void main() 
{
    vec3 pos = aPos;
    vec3 normal = aNormal;

     vec3 waveOffset = vec3(0.0);
    vec3 waveNormal = vec3(0.0, 1.0, 0.0);
    
    // Onda 1
    waveOffset += GerstnerWave(pos.xz, u_wave1.xy, u_wave1.z, u_wave1.w, u_time);
    waveNormal += GerstnerWaveNormal(pos.xz, u_wave1.xy, u_wave1.z, u_wave1.w, u_time);
    
    // Onda 2
    waveOffset += GerstnerWave(pos.xz, u_wave2.xy, u_wave2.z, u_wave2.w, u_time);
    waveNormal += GerstnerWaveNormal(pos.xz, u_wave2.xy, u_wave2.z, u_wave2.w, u_time);
    
    // Onda 3
    waveOffset += GerstnerWave(pos.xz, u_wave3.xy, u_wave3.z, u_wave3.w, u_time);
    waveNormal += GerstnerWaveNormal(pos.xz, u_wave3.xy, u_wave3.z, u_wave3.w, u_time);
    
    // Onda 4
    waveOffset += GerstnerWave(pos.xz, u_wave4.xy, u_wave4.z, u_wave4.w, u_time);
    waveNormal += GerstnerWaveNormal(pos.xz, u_wave4.xy, u_wave4.z, u_wave4.w, u_time);
    
    // Aplicar offset
    pos += waveOffset * u_waveHeight;
    normal = normalize(waveNormal);


    vec4 worldPos = model * vec4(pos, 1.0);
    WorldPos = worldPos.xyz;
    ClipSpace = projection * view * worldPos;
    gl_Position = ClipSpace;
    TexCoord = aTexCoord;
    ToCameraVector = cameraPos - worldPos.xyz;
    v_normal = normal;

    v_bumpMapTexCoord = aTexCoord / u_waveLength + u_time * u_windForce * u_windDirection;

}
)";

static const char* kOceanFS = R"(
out vec4 FragColor;

in vec4 ClipSpace;
in vec2 TexCoord;
in vec3 ToCameraVector;
in vec3 WorldPos;
in vec3 v_normal;
in vec2 v_bumpMapTexCoord;

uniform sampler2D reflectionTexture;
uniform sampler2D refractionTexture;
uniform sampler2D refractionDepth;
uniform sampler2D waterBump;
uniform sampler2D foamTexture;

uniform vec3 u_cameraPosition;
uniform float u_waveHeight;
uniform vec4 u_waterColor;
uniform float u_colorBlendFactor;
uniform float u_time;
uniform float mult;

 
uniform float u_foamRange;      // Distância da borda (substitui foamEdgeDistance)
uniform float u_foamScale;      // Escala da textura
uniform float u_foamSpeed;      // Velocidade da animação
uniform float u_foamIntensity;  // Intensidade geral (0-1)
uniform float u_shoreFade;      // coregl: soft edge (world units), like the waterplane

const float foamCutoff = 0.5;   

void main() 
{

    float distToCamera = length(u_cameraPosition - WorldPos);
    float lodFactor = smoothstep(50.0, 100.0, distToCamera);


    // Bump distortion
    vec4 bumpColor = texture(waterBump, v_bumpMapTexCoord);
    vec2 perturbation = u_waveHeight * (bumpColor.rg - 0.5);
    perturbation *= (1.0 - lodFactor * 0.5);
    
    // NDC coordinates
    vec2 ndc = (ClipSpace.xy / ClipSpace.w) * 0.5 + 0.5;
    vec2 reflectTexCoords = vec2(ndc.x, 1.0 - ndc.y);
    vec2 refractTexCoords = vec2(ndc.x, ndc.y);
    
    // Depth calculation
    float near = 0.1;
    float far = 1000.0;
    
    float depth = texture(refractionDepth, refractTexCoords).r;
    float floorDistance = 2.0 * near * far / (far + near - (2.0 * depth - 1.0) * (far - near));
    
    depth = gl_FragCoord.z;
    float waterDistance = 2.0 * near * far / (far + near - (2.0 * depth - 1.0) * (far - near));
    float waterDepth = floorDistance - waterDistance;
    if (waterDepth < 0.0) 
    {
         discard;
         return;
    }
    float normalizedDepth = clamp(waterDepth / mult, 0.0, 1.0);




 
    
    // Apply distortion
    reflectTexCoords = clamp(reflectTexCoords + perturbation, 0.001, 0.999);
    refractTexCoords = clamp(refractTexCoords + perturbation, 0.001, 0.999);
    
    vec4 reflectColor = texture(reflectionTexture, reflectTexCoords);
    vec4 refractColor = texture(refractionTexture, refractTexCoords);
    
    // Fresnel
    vec3 eyeVector = normalize(u_cameraPosition - WorldPos);
    vec3 upVector = vec3(0.0, 1.0, 0.0);
    float fresnelTerm = max(dot(eyeVector, upVector), 0.0);
    
    vec4 combinedColor = refractColor * fresnelTerm + reflectColor * (1.0 - fresnelTerm);
    vec4 finalColor = u_colorBlendFactor * u_waterColor + (1.0 - u_colorBlendFactor) * combinedColor;

 
        
    
    
    // === FOAM SYSTEM ===
    
    // 1. Edge foam (shore/shallow water)
    float edgeFoam = smoothstep(u_foamRange, 0.0, waterDepth);
    edgeFoam = pow(edgeFoam, 2.0);
    
    // 2. Foam texture com animação (2 camadas para mais detalhe)
    vec2 foamUV1 = WorldPos.xz * u_foamScale + vec2(u_time * u_foamSpeed, u_time * u_foamSpeed * 0.6);
    vec2 foamUV2 = WorldPos.xz * u_foamScale * 0.7 - vec2(u_time * u_foamSpeed * 0.8, u_time * u_foamSpeed);
    
    float foamPattern1 = texture(foamTexture, foamUV1).r;
    float foamPattern2 = texture(foamTexture, foamUV2).r;
    float foamPattern = (foamPattern1 + foamPattern2) * 0.5;
    
    // 3. Wave crest foam (baseado na normal)
    float waveHeight = 1.0 - v_normal.y;
    float crestFoam = smoothstep(0.4, 0.8, waveHeight) * 0.5;
    
    // 4. Combinar todos os tipos de foam
    float foamFactor = max(edgeFoam, crestFoam);
    foamFactor = foamFactor * smoothstep(foamCutoff - 0.1, foamCutoff + 0.1, foamPattern);
    foamFactor *= u_foamIntensity;   

    foamFactor *= (1.0 - lodFactor * 0.7);

    float foamDistanceFade = 1.0 - smoothstep(2.0, 50.0, distToCamera);
    foamFactor *= foamDistanceFade;
    
    // Cor do foam
    vec3 foamColor = vec3(0.95, 0.98, 1.0);
    
   finalColor.rgb = mix(finalColor.rgb, foamColor, foamFactor);
    
    
    // coregl: the surface alpha-fades where it meets the terrain, exactly
    // like the waterplane — no hard-colored contact line
    finalColor.a = clamp(waterDepth / u_shoreFade, 0.0, 1.0);
    FragColor = finalColor;
}
)";

// ── procedural sky: drawn after the opaque pass at depth 1.0 (only where
// nothing else rendered). Zenith/horizon gradient, sun disc + halo and a
// dusk tint, all driven by the sun direction — animate the light over time
// and the sky follows. ──
static const char* kSkyVS = R"(
out vec2 v_uv;
void main()
{
    // one triangle covering the screen, pinned to the far plane
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = corner;
    gl_Position = vec4(corner * 2.0 - 1.0, 1.0, 1.0);
}
)";

// skybox: same fullscreen-triangle pass as the procedural sky, but the
// per-pixel view direction samples a cubemap — no cube geometry needed
static const char* kSkyboxFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform mat4 u_invViewProj;
uniform vec3 u_cameraPos;
uniform samplerCube u_sky;

void main()
{
    vec2 ndc = v_uv * 2.0 - 1.0;
    vec4 farPt = u_invViewProj * vec4(ndc, 1.0, 1.0);
    vec3 dir = normalize(farPt.xyz / farPt.w - u_cameraPos);
    OutColor = vec4(texture(u_sky, dir).rgb, 1.0);
}
)";

// skydome: equirectangular panorama sampled by view direction (Ogre's
// skydome without the dome mesh)
static const char* kSkydomeFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform mat4 u_invViewProj;
uniform vec3 u_cameraPos;
uniform sampler2D u_sky;

void main()
{
    vec2 ndc = v_uv * 2.0 - 1.0;
    vec4 farPt = u_invViewProj * vec4(ndc, 1.0, 1.0);
    vec3 dir = normalize(farPt.xyz / farPt.w - u_cameraPos);
    vec2 uv = vec2(atan(dir.z, dir.x) * 0.15915494 + 0.5, 0.5 - asin(dir.y) * 0.31830989);
    OutColor = vec4(texture(u_sky, uv).rgb, 1.0);
}
)";

static const char* kSkyFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform mat4 u_invViewProj;
uniform vec3 u_cameraPos;
uniform vec3 u_sunDir; // direction TO the sun

void main()
{
    vec2 ndc = v_uv * 2.0 - 1.0;
    vec4 farPt = u_invViewProj * vec4(ndc, 1.0, 1.0);
    vec3 dir = normalize(farPt.xyz / farPt.w - u_cameraPos);

    float sunH = u_sunDir.y;                       // sun elevation
    float day = smoothstep(-0.08, 0.25, sunH);     // 0 night .. 1 day
    float dusk = 1.0 - smoothstep(0.08, 0.45, abs(sunH));

    vec3 zenith = mix(vec3(0.02, 0.03, 0.08), vec3(0.22, 0.45, 0.85), day);
    vec3 horizon = mix(vec3(0.05, 0.06, 0.10), vec3(0.72, 0.82, 0.92), day);

    // dusk tint hugs the horizon around the sun's azimuth
    vec3 flatDir = normalize(vec3(dir.x, 0.0, dir.z + 1e-4));
    vec3 flatSun = normalize(vec3(u_sunDir.x, 0.0, u_sunDir.z + 1e-4));
    float toSun = max(dot(flatDir, flatSun), 0.0);
    horizon = mix(horizon, vec3(0.98, 0.48, 0.20), dusk * pow(toSun, 3.0) * 0.85);

    float h = clamp(dir.y, 0.0, 1.0);
    vec3 col = mix(horizon, zenith, pow(h, 0.6));
    if (dir.y < 0.0) // haze below the horizon line
        col = mix(horizon, horizon * 0.55, clamp(-dir.y * 3.0, 0.0, 1.0));

    // sun disc + halo, fading out once it sets
    float sunVis = smoothstep(-0.12, -0.02, sunH);
    float d = dot(dir, u_sunDir);
    float disc = smoothstep(0.9993, 0.9998, d);
    float halo = pow(max(d, 0.0), 400.0) * 0.5 + pow(max(d, 0.0), 32.0) * 0.12;
    vec3 sunColor = mix(vec3(1.0, 0.45, 0.15), vec3(1.0, 0.98, 0.92), smoothstep(0.0, 0.35, sunH));
    col += sunColor * (disc * 1.2 + halo) * sunVis;

    OutColor = vec4(col, 1.0);
}
)";

// ── particle billboards: vertices already baked in world space (the CPU
// sim writes camera-facing quads directly), so the vertex stage only
// applies viewProj. Per-particle color rides in the tangent slot (unused
// by billboards) rather than adding a color field to MeshVertex globally. ──
static const char* kParticleVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 2) in vec4 a_colorAsTangent;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_viewProj;
out vec2 v_uv;
out vec4 v_color;
void main()
{
    v_uv = a_uv;
    v_color = a_colorAsTangent;
    gl_Position = u_viewProj * vec4(a_position, 1.0);
}
)";

static const char* kParticleFS = R"(
in vec2 v_uv;
in vec4 v_color;
out vec4 OutColor;
uniform sampler2D u_tex;
void main()
{
    vec4 tex = texture(u_tex, v_uv);
    vec4 c = tex * v_color;
    if (c.a < 0.003) discard;
    OutColor = c;
}
)";

// ── grass: wind sway in the vertex stage (top of the blade swings, base
// stays planted — h=1-uv.y so uv.y=0 is the tip), alpha-cutout in the
// fragment stage (discard, no blend/sort needed since it's binary visible-
// or-not). Ported from tmp/core/GrassSystem's foliage shader. ──
static const char* kGrassVS = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 2) in vec4 a_colorAsTangent;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_viewProj;
uniform float u_time;
uniform vec3 u_windDir;
uniform float u_windStrength;
uniform float u_windSpeed;
out vec2 v_uv;
out vec4 v_color;
void main()
{
    v_uv = a_uv;
    v_color = a_colorAsTangent;
    float h = 1.0 - a_uv.y; // tip = 1, base = 0
    float phase = a_pos.x * 0.15 + a_pos.z * 0.15;
    float s = sin(u_time * u_windSpeed + phase);
    vec3 p = a_pos + u_windDir * (s * u_windStrength * h * h); // h^2: only the tip sways
    gl_Position = u_viewProj * vec4(p, 1.0);
}
)";

static const char* kGrassFS = R"(
in vec2 v_uv;
in vec4 v_color;
out vec4 OutColor;
uniform sampler2D u_tex;
uniform float u_cutout;
uniform vec3 u_lightDir;
uniform vec3 u_lightColor;
uniform float u_ambient;
void main()
{
    vec4 t = texture(u_tex, v_uv) * v_color;
    if (t.a < u_cutout) discard;
    float ndl = max(dot(vec3(0.0, 1.0, 0.0), -normalize(u_lightDir)), 0.0);
    vec3 c = t.rgb * (u_ambient + (ndl * 0.5 + 0.5) * u_lightColor * 0.7);
    OutColor = vec4(c, 1.0);
}
)";

// ── trees: same wind-sway/alpha-cutout technique as grass, but the tree's
// texture is usually an atlas (see TreeSystemNode::set_atlas_grid), so
// uv.y is a real texture coordinate inside whatever cell a tree picked,
// not a 0..1 local blade height — the height fraction rides the otherwise-
// unused a_normal.x instead (TreeSystemNode::addQuad sets it directly;
// this shader never treats it as a lighting normal). Fragment stage is
// identical to grass's (kGrassFS) — reused as-is, no separate copy. ──
static const char* kTreeVS = R"(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal; // repurposed: x = local height, 0 base / 1 tip
layout(location = 2) in vec4 a_colorAsTangent;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_viewProj;
uniform float u_time;
uniform vec3 u_windDir;
uniform float u_windStrength;
uniform float u_windSpeed;
out vec2 v_uv;
out vec4 v_color;
void main()
{
    v_uv = a_uv;
    v_color = a_colorAsTangent;
    float h = a_normal.x;
    float phase = a_pos.x * 0.15 + a_pos.z * 0.15;
    float s = sin(u_time * u_windSpeed + phase);
    vec3 p = a_pos + u_windDir * (s * u_windStrength * h * h); // h^2: only the canopy sways
    gl_Position = u_viewProj * vec4(p, 1.0);
}
)";

// debug overlay: shows an extra view's texture in a corner rect
static const char* kDebugFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2D u_tex;
void main()
{
    // shown raw (no vertical flip): a reflection view reads upside down,
    // which makes it obvious the overlay is the extra view, not the scene
    OutColor = vec4(texture(u_tex, v_uv).rgb, 1.0);
}
)";

// raw shadow-map depth, one array layer, as grayscale — for looking at
// what actually got rasterized into the depth map directly instead of
// inferring it from receiver-side shading symptoms (SceneRenderer::
// set_show_shadow_map)
static const char* kShadowDebugFS = R"(
in vec2 v_uv;
out vec4 OutColor;
uniform sampler2DArray u_tex;
uniform int u_layer;
void main()
{
    float d = texture(u_tex, vec3(v_uv, float(u_layer))).r;
    OutColor = vec4(vec3(d), 1.0);
}
)";

// ── terrain shader (texture splatting, multi-layer) ──
static const char* kTerrainVS = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 a_tangent;
layout(location = 3) in vec2 a_uv;
uniform mat4 u_model;
uniform mat4 u_viewProj;
uniform mat4 u_view;
uniform vec4 u_clipPlane;
CLIP_VARYING
out vec3 v_normal;
out vec2 v_uv;
out vec3 v_worldPos;
out float v_viewDepth;
void main()
{
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    v_worldPos = worldPos.xyz;
    v_normal = normalize(mat3(u_model) * a_normal);
    v_uv = a_uv;
    v_viewDepth = -(u_view * worldPos).z; // positive distance ahead of the eye
    CLIP_SETUP(dot(worldPos, u_clipPlane));
    gl_Position = u_viewProj * worldPos;
}
)";

// splatting + the same CSM occlusion as the forward shader (functions
// copied verbatim: Poisson near, 5x5 grid far, slope bias, cross-fade)
static const char* kTerrainFS = R"(
in vec3 v_normal;
in vec2 v_uv;
in vec3 v_worldPos;
in float v_viewDepth;
CLIP_VARYING
out vec4 OutColor;

uniform vec3 u_lightDir;
uniform vec3 u_cameraPos;
uniform vec3 u_ambient;

// up to 8 diffuse layers + 2 blend maps (RGBA = 4 layers each)
uniform sampler2D u_layerDiffuse[8];
uniform sampler2D u_blendMap0;
uniform sampler2D u_blendMap1;
uniform float u_layerTiling[8];
uniform int u_layerCount;

uniform sampler2DArray u_shadowMap;
uniform mat4 u_lightViewProj[4];
uniform float u_splits[4]; // far edge of each cascade, in view depth
uniform int u_cascadeCount; // 0 = shadows off
uniform vec2 u_shadowMapSize;
uniform float u_shadowNormalBias; // see kFwdFS's declaration of the same name

// linear distance fog: x = start, y = end; y <= 0 disables
uniform vec3 u_fogColor;
uniform vec2 u_fogRange;

const vec2 kPoisson[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725),
    vec2(-0.094184101, -0.92938870), vec2(0.34495938, 0.29387760),
    vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
    vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590),
    vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790));

float shadowSample(int layer, vec2 uv)
{
    return texture(u_shadowMap, vec3(uv, float(layer))).r;
}

float shadowBias(int layer, float baseBias, float slopeBias)
{
    float ndl = max(dot(normalize(v_normal), -u_lightDir), 0.0);
    return (baseBias + slopeBias * (1.0 - ndl)) * (1.0 + float(layer) * 0.2);
}

float shadowPoisson(int layer, vec3 p)
{
    float bias = shadowBias(layer, 0.0005, 0.0006);
    vec2 texel = 1.0 / u_shadowMapSize;
    float occ = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        float d = shadowSample(layer, p.xy + kPoisson[i] * texel * 1.4);
        occ += (p.z - bias) > d ? 1.0 : 0.0;
    }
    return occ / 16.0;
}

float shadowGrid(int layer, vec3 p)
{
    float bias = shadowBias(layer, 0.0008, 0.0006);
    vec2 texel = 1.0 / u_shadowMapSize;
    float occ = 0.0;
    for (int x = -2; x <= 2; ++x)
        for (int y = -2; y <= 2; ++y)
            occ += (p.z - bias) > shadowSample(layer, p.xy + vec2(x, y) * texel) ? 1.0 : 0.0;
    return occ / 25.0;
}

float shadowOcclusion(int layer)
{
    vec3 offsetPos = v_worldPos + normalize(v_normal) * (u_shadowNormalBias * (1.0 + float(layer)));
    vec4 lp = u_lightViewProj[layer] * vec4(offsetPos, 1.0);
    vec3 p = lp.xyz / lp.w * 0.5 + 0.5;
    if (p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) return 0.0;
    if (layer <= 1) return shadowPoisson(layer, p);
    return shadowGrid(layer, p);
}

void main()
{
    CLIP_APPLY

    vec3 N = normalize(v_normal);
    vec3 L = normalize(-u_lightDir);
    float NdotL = max(dot(N, L), 0.0);

    float occlusion = 0.0;
    if (u_cascadeCount > 0)
    {
        int layer = u_cascadeCount - 1;
        for (int i = 0; i < u_cascadeCount; ++i)
        {
            if (v_viewDepth < u_splits[i])
            {
                layer = i;
                break;
            }
        }
        // cross-fade into the next cascade over the last 15% of this one
        if (layer < u_cascadeCount - 1)
        {
            float edge = u_splits[layer];
            float blend = smoothstep(edge * 0.85, edge, v_viewDepth);
            occlusion = (blend > 0.001)
                            ? mix(shadowOcclusion(layer), shadowOcclusion(layer + 1), blend)
                            : shadowOcclusion(layer);
        }
        else
        {
            occlusion = shadowOcclusion(layer);
        }
    }
    NdotL *= (1.0 - occlusion);

    // Start with layer 0 (base layer, always full weight)
    vec4 diffuse = texture(u_layerDiffuse[0], v_uv * u_layerTiling[0]);

    if (u_layerCount > 1)
    {
        vec4 blend0 = texture(u_blendMap0, v_uv);
        float w1 = blend0.r;
        float w2 = blend0.g;
        float w3 = blend0.b;
        float w4 = blend0.a;

        if (u_layerCount > 1) diffuse = mix(diffuse, texture(u_layerDiffuse[1], v_uv * u_layerTiling[1]), w1);
        if (u_layerCount > 2) diffuse = mix(diffuse, texture(u_layerDiffuse[2], v_uv * u_layerTiling[2]), w2);
        if (u_layerCount > 3) diffuse = mix(diffuse, texture(u_layerDiffuse[3], v_uv * u_layerTiling[3]), w3);
        if (u_layerCount > 4) diffuse = mix(diffuse, texture(u_layerDiffuse[4], v_uv * u_layerTiling[4]), w4);

        if (u_layerCount > 5)
        {
            vec4 blend1 = texture(u_blendMap1, v_uv);
            if (u_layerCount > 5) diffuse = mix(diffuse, texture(u_layerDiffuse[5], v_uv * u_layerTiling[5]), blend1.r);
            if (u_layerCount > 6) diffuse = mix(diffuse, texture(u_layerDiffuse[6], v_uv * u_layerTiling[6]), blend1.g);
            if (u_layerCount > 7) diffuse = mix(diffuse, texture(u_layerDiffuse[7], v_uv * u_layerTiling[7]), blend1.b);
        }
    }

    vec3 ambient = diffuse.rgb * u_ambient;
    vec3 lit = diffuse.rgb * NdotL;
    vec3 color = ambient + lit;

    if (u_fogRange.y > 0.0)
    {
        float dist = length(v_worldPos - u_cameraPos);
        float fog = clamp((dist - u_fogRange.x) / (u_fogRange.y - u_fogRange.x), 0.0, 1.0);
        color = mix(color, u_fogColor, fog);
    }

    OutColor = vec4(color, 1.0);
}
)";
