// GLSL 330 versions of the built-in shaders (included by ShaderLibrary.cpp).
// Constant buffers: see ShaderTypes.h. Samplers t0..t7 are bound to texture
// units 0..7 by the OpenGL backend.

namespace GLSL {

// ---------------------------------------------------------------------------
// Fullscreen triangle (3 vertices, no buffers). v_UV has (0,0) bottom-left.
// ---------------------------------------------------------------------------
inline const char* FullscreenVS = R"(
#version 330 core
out vec2 v_UV;
out vec2 v_NDC;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_UV = p;
    v_NDC = p * 2.0 - 1.0;
    gl_Position = vec4(v_NDC, 1.0, 1.0);
}
)";

// ---------------------------------------------------------------------------
// Lit
// ---------------------------------------------------------------------------
#define LAPIS_GLSL_LIT_CB0 R"(
struct PointLight { vec4 PositionRange; vec4 Color; };
layout(std140) uniform CB0 {
    mat4 u_ViewProjection;
    mat4 u_LightSpace[4];
    vec4 u_CascadeSplits;
    vec4 u_CascadeTexel;
    vec4 u_CascadeBias;
    vec4 u_CameraPos;       // w = shadow distance
    vec4 u_CameraForward;   // w = cascade count
    vec4 u_SunDirection;
    vec4 u_SunColor;
    vec4 u_AmbientSky;      // w = sky light intensity
    vec4 u_AmbientGround;
    vec4 u_FogColorDensity;
    vec4 u_FogParams;       // height falloff, base height, sun inscattering
    vec4 u_SkyZenith;
    vec4 u_SkyHorizon;
    vec4 u_SkyGround;
    vec4 u_Params;          // env intensity, shadow atlas texel, shadows enabled, PCF radius
    vec4 u_LightCount;
    PointLight u_Lights[16];
};
layout(std140) uniform CB1 {
    vec4 u_Albedo;
    vec4 u_EmissiveMetallic;
    vec4 u_MaterialParams;   // roughness, unlit, tiling.xy
    vec4 u_MaterialMaps;     // normal map scale (0 = none), occlusion strength, alpha cutoff (0 = off), two-sided
};
)"

// Sky model shared by the Lit and Sky shaders: the user's gradient, a warm
// sunrise/sunset band, night darkening and a Mie glow around the sun.
#define LAPIS_GLSL_SKY_FN R"(
float SunNight(vec3 s) { return clamp(s.y * 3.0 + 0.85, 0.06, 1.0); }
vec3 SkyColor(vec3 d) {
    vec3 s = normalize(-u_SunDirection.xyz);
    float h = d.y;
    vec3 sky = h > 0.0 ? mix(u_SkyHorizon.rgb, u_SkyZenith.rgb, pow(h, 0.3))
                       : mix(u_SkyHorizon.rgb, u_SkyGround.rgb, pow(min(-h * 3.0, 1.0), 0.5));
    float toward = max(dot(d, s), 0.0);
    float low = clamp(1.0 - s.y * 3.0, 0.0, 1.0) * clamp(s.y * 8.0 + 1.0, 0.0, 1.0);
    float band = pow(1.0 - min(abs(h), 1.0), 5.0);
    vec3 warm = vec3(1.0, 0.42, 0.16) * dot(u_SkyHorizon.rgb, vec3(0.333)) * 1.8;
    sky = mix(sky, warm, low * band * (0.25 + 0.75 * toward * toward));
    sky *= SunNight(s);
    sky += u_SunColor.rgb * (pow(toward, 6.0) * 0.035 + pow(toward, 48.0) * 0.12) * step(-0.1, h);
    return sky;
}
)"

inline const char* LitVS = "#version 330 core\n" LAPIS_GLSL_LIT_CB0 R"(
layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_UV;
layout(location = 3) in vec4 a_Row0;    // per instance: model matrix rows 0-2
layout(location = 4) in vec4 a_Row1;
layout(location = 5) in vec4 a_Row2;
layout(location = 7) in vec4 a_Tint;    // per instance (RGBA8)
layout(location = 8) in vec4 a_Color;   // per vertex (RGBA8)
out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_UV;
out vec4 v_Tint;
void main() {
    v_Tint = a_Tint * a_Color;
    vec4 p = vec4(a_Position, 1.0);
    vec4 world = vec4(dot(a_Row0, p), dot(a_Row1, p), dot(a_Row2, p), 1.0);
    v_WorldPos = world.xyz;
    // mat3(rows) is the transpose of the model's 3x3, so its inverse is the
    // inverse-transpose (normal matrix).
    v_Normal = inverse(mat3(a_Row0.xyz, a_Row1.xyz, a_Row2.xyz)) * a_Normal;
    v_UV = a_UV * u_MaterialParams.zw;
    gl_Position = u_ViewProjection * world;
}
)";

inline const char* LitFS = "#version 330 core\n" LAPIS_GLSL_LIT_CB0 LAPIS_GLSL_SKY_FN R"(
const float PI = 3.14159265;
in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_UV;
in vec4 v_Tint;
uniform sampler2D t0;          // albedo (sRGB texture)
uniform sampler2DShadow t1;    // sun shadow atlas (2x2 cascades)
uniform sampler2D t2;          // normal map (tangent space, linear)
uniform sampler2D t3;          // metallic-roughness (G roughness, B metallic)
uniform sampler2D t4;          // ambient occlusion (R)
uniform sampler2D t5;          // emissive (sRGB)
out vec4 o_Color;

// Normal mapping without vertex tangents: the tangent frame comes from the
// screen-space derivatives of position and UV (solved explicitly, so the
// result does not depend on the API's screen orientation).
vec3 PerturbNormal(vec3 N, vec3 p, vec2 uv, vec3 tn) {
    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    float det = duv1.x * duv2.y - duv2.x * duv1.y;
    float s = det < 0.0 ? -1.0 : 1.0;
    vec3 T = (dp1 * duv2.y - dp2 * duv1.y) * s;
    vec3 B = (dp2 * duv1.x - dp1 * duv2.x) * s;
    T -= N * dot(N, T);
    B -= N * dot(N, B);
    float invmax = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-24));
    return normalize(mat3(T * invmax, B * invmax, N) * tn);
}

// ---- shadows: cascaded shadow maps with normal offset + PCF ----
float CascadeShadow(int c, vec3 N, float NdotL) {
    vec3 offsetPos = v_WorldPos + N * u_CascadeTexel[c] * (1.5 - NdotL * 0.5);
    vec4 ls = u_LightSpace[c] * vec4(offsetPos, 1.0);
    vec3 p = ls.xyz / ls.w * 0.5 + 0.5;
    if (p.z > 1.0) return 1.0;
    vec2 cell = vec2(float(c % 2), c < 2 ? 0.5 : 0.0);
    float texel = u_Params.y;
    int r = int(u_Params.w + 0.5);
    float margin = (float(r) + 1.0) * texel;
    vec2 lo = cell + margin, hi = cell + 0.5 - margin;
    vec2 uv = cell + clamp(p.xy, 0.0, 1.0) * 0.5;
    float depth = p.z - u_CascadeBias[c] * (2.0 - NdotL);
    float lit = 0.0;
    for (int x = -r; x <= r; ++x)
        for (int y = -r; y <= r; ++y)
            lit += texture(t1, vec3(clamp(uv + vec2(x, y) * texel, lo, hi), depth));
    float n = float(2 * r + 1);
    return lit / (n * n);
}

float SunShadow(vec3 N, float NdotL) {
    if (u_Params.z < 0.5) return 1.0;
    float depth = dot(v_WorldPos - u_CameraPos.xyz, u_CameraForward.xyz);
    int count = int(u_CameraForward.w + 0.5);
    float maxDist = u_CameraPos.w;
    if (depth > maxDist) return 1.0;
    int c = 0;
    for (int i = 0; i < 4; ++i) { if (i < count && depth > u_CascadeSplits[i]) c = i + 1; }
    if (c >= count) return 1.0;
    float s = CascadeShadow(c, N, NdotL);
    // Blend into the next cascade near the end of this one (no visible seams).
    float end = u_CascadeSplits[c];
    float start = c > 0 ? u_CascadeSplits[c - 1] : 0.0;
    float blend = clamp((depth - (end - (end - start) * 0.12)) / max((end - start) * 0.12, 1e-3), 0.0, 1.0);
    if (blend > 0.0 && c + 1 < count) s = mix(s, CascadeShadow(c + 1, N, NdotL), blend);
    // Fade out at the shadow distance.
    float fade = clamp((maxDist - depth) / (maxDist * 0.1), 0.0, 1.0);
    return mix(1.0, s, fade);
}

// ---- physically based shading (GGX / Smith / Schlick) ----
float D_GGX(float NoH, float a) {
    float a2 = a * a;
    float d = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (PI * d * d);
}
float V_SmithGGX(float NoV, float NoL, float a) {
    float v = NoL * (NoV * (1.0 - a) + a);
    float l = NoV * (NoL * (1.0 - a) + a);
    return 0.5 / max(v + l, 1e-5);
}
vec3 F_Schlick(vec3 F0, float VoH) { return F0 + (1.0 - F0) * pow(1.0 - VoH, 5.0); }

vec3 Shade(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float roughness, float metallic) {
    float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return vec3(0.0);
    vec3  H = normalize(L + V);
    float NoV = max(dot(N, V), 1e-4);
    float NoH = max(dot(N, H), 0.0);
    float a = max(roughness * roughness, 0.002);
    vec3  F0 = mix(vec3(0.04), albedo, metallic);
    vec3  F = F_Schlick(F0, max(dot(V, H), 0.0));
    vec3  spec = D_GGX(NoH, a) * V_SmithGGX(NoV, NoL, a) * F;
    vec3  diffuse = (1.0 - F) * (1.0 - metallic) * albedo / PI;
    return (diffuse + spec) * radiance * NoL;
}

// Sky light: irradiance from the sky gradient + a cheap environment BRDF.
vec3 Irradiance(vec3 n) {
    vec3 up = mix(u_SkyHorizon.rgb, u_SkyZenith.rgb, 0.55);
    vec3 down = u_SkyGround.rgb * 0.6 + u_SkyHorizon.rgb * 0.15;
    vec3 irr = mix(down, up, smoothstep(-1.0, 1.0, n.y)) + u_SkyHorizon.rgb * 0.2 * (1.0 - abs(n.y));
    return irr * SunNight(normalize(-u_SunDirection.xyz));
}
vec3 EnvBRDFApprox(vec3 F0, float roughness, float NoV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    vec2 AB = vec2(-1.04, 1.04) * a004 + r.zw;
    return F0 * AB.x + AB.y;
}

void main() {
    // Every texture fetch and derivative happens before a possible discard.
    vec4 tex = texture(t0, v_UV);
    vec4 mr = texture(t3, v_UV);
    float ao = mix(1.0, texture(t4, v_UV).r, u_MaterialMaps.y);
    vec3 emissive = u_EmissiveMetallic.rgb * texture(t5, v_UV).rgb;
    vec3 albedo = pow(u_Albedo.rgb * v_Tint.rgb, vec3(2.2)) * tex.rgb;
    float alpha = u_Albedo.a * v_Tint.a * tex.a;
    vec3 N = normalize(v_Normal);
    if (!gl_FrontFacing) N = -N;
    if (u_MaterialMaps.x != 0.0) {
        vec3 tn = texture(t2, v_UV).xyz * 2.0 - 1.0;
        tn.xy *= u_MaterialMaps.x;
        N = PerturbNormal(N, v_WorldPos, v_UV, normalize(tn));
    }
    if (alpha < u_MaterialMaps.z) discard;   // masked (cut-out) materials
    if (u_MaterialParams.y > 0.5) { o_Color = vec4(albedo + emissive, alpha); return; }
    float roughness = clamp(u_MaterialParams.x * mr.g, 0.045, 1.0);
    float metallic = clamp(u_EmissiveMetallic.w * mr.b, 0.0, 1.0);

    vec3 V = normalize(u_CameraPos.xyz - v_WorldPos);
    vec3 L = normalize(-u_SunDirection.xyz);
    float NoL = max(dot(N, L), 0.0);
    float shadow = NoL > 0.0 ? SunShadow(N, NoL) : 0.0;
    vec3 color = Shade(N, V, L, u_SunColor.rgb, albedo, roughness, metallic) * shadow;

    int count = int(u_LightCount.x + 0.5);
    for (int i = 0; i < count; ++i) {
        vec3  toLight = u_Lights[i].PositionRange.xyz - v_WorldPos;
        float d = length(toLight);
        float window = clamp(1.0 - pow(d / u_Lights[i].PositionRange.w, 4.0), 0.0, 1.0);
        float atten = window * window / (d * d + 1.0);
        color += Shade(N, V, toLight / max(d, 1e-4), u_Lights[i].Color.rgb * atten, albedo, roughness, metallic);
    }

    // Sky light (diffuse + specular reflections of the sky).
    float NoV = max(dot(N, V), 1e-4);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 specColor = EnvBRDFApprox(F0, roughness, NoV);
    color += Irradiance(N) * albedo * (1.0 - metallic) * u_AmbientSky.w * ao;
    vec3 R = reflect(-V, N);
    vec3 env = mix(SkyColor(R), Irradiance(R), smoothstep(0.0, 0.8, roughness));
    float occlusion = mix(0.35, 1.0, shadow) * clamp(1.0 + dot(R, N), 0.0, 1.0);
    color += env * specColor * u_Params.x * mix(1.0, occlusion, 1.0 - roughness * 0.5) * ao;
    color += emissive;

    // Height fog that takes the sky's color (sunsets tint it), plus sun inscattering.
    vec3 toPixel = v_WorldPos - u_CameraPos.xyz;
    float dist = length(toPixel);
    vec3 vdir = toPixel / max(dist, 1e-4);
    float base = 1.0 - exp(-pow(dist * u_FogColorDensity.w, 2.0));
    float heightAtt = exp(-max(v_WorldPos.y - u_FogParams.y, 0.0) * u_FogParams.x);
    float fog = clamp(base * mix(1.0, heightAtt, 0.75), 0.0, 1.0);
    vec3 fogColor = SkyColor(normalize(vec3(vdir.x, max(vdir.y, 0.0) * 0.25 + 0.02, vdir.z)));
    fogColor += u_SunColor.rgb * pow(max(dot(vdir, L), 0.0), 8.0) * u_FogParams.z;
    color = mix(color, fogColor, fog);
    o_Color = vec4(color, alpha);
}
)";
#undef LAPIS_GLSL_LIT_CB0

// ---------------------------------------------------------------------------
// Shadow depth, debug lines
// ---------------------------------------------------------------------------
inline const char* ShadowVS = R"(
#version 330 core
layout(std140) uniform CB0 { mat4 u_LightSpace; };
layout(location = 0) in vec3 a_Position;
layout(location = 3) in vec4 a_Row0;
layout(location = 4) in vec4 a_Row1;
layout(location = 5) in vec4 a_Row2;
void main() {
    vec4 p = vec4(a_Position, 1.0);
    gl_Position = u_LightSpace * vec4(dot(a_Row0, p), dot(a_Row1, p), dot(a_Row2, p), 1.0);
}
)";
inline const char* ShadowFS = R"(
#version 330 core
void main() {}
)";

// Shadows of masked (cut-out) materials: the albedo alpha decides.
inline const char* ShadowMaskedVS = R"(
#version 330 core
layout(std140) uniform CB0 { mat4 u_LightSpace; };
layout(std140) uniform CB1 { vec4 u_Albedo; vec4 u_EmissiveMetallic; vec4 u_MaterialParams; vec4 u_MaterialMaps; };
layout(location = 0) in vec3 a_Position;
layout(location = 2) in vec2 a_UV;
layout(location = 3) in vec4 a_Row0;
layout(location = 4) in vec4 a_Row1;
layout(location = 5) in vec4 a_Row2;
layout(location = 7) in vec4 a_Tint;
layout(location = 8) in vec4 a_Color;
out vec2 v_UV;
out float v_Alpha;
void main() {
    vec4 p = vec4(a_Position, 1.0);
    v_UV = a_UV * u_MaterialParams.zw;
    v_Alpha = u_Albedo.a * a_Tint.a * a_Color.a;
    gl_Position = u_LightSpace * vec4(dot(a_Row0, p), dot(a_Row1, p), dot(a_Row2, p), 1.0);
}
)";
inline const char* ShadowMaskedFS = R"(
#version 330 core
layout(std140) uniform CB1 { vec4 u_Albedo; vec4 u_EmissiveMetallic; vec4 u_MaterialParams; vec4 u_MaterialMaps; };
uniform sampler2D t0;
in vec2 v_UV;
in float v_Alpha;
void main() { if (texture(t0, v_UV).a * v_Alpha < u_MaterialMaps.z) discard; }
)";

inline const char* LineVS = R"(
#version 330 core
layout(std140) uniform CB0 { mat4 u_ViewProjection; };
layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec4 a_Color;
out vec4 v_Color;
void main() { v_Color = a_Color; gl_Position = u_ViewProjection * vec4(a_Position, 1.0); }
)";
inline const char* LineFS = R"(
#version 330 core
in vec4 v_Color;
out vec4 o_Color;
void main() { o_Color = vec4(pow(v_Color.rgb, vec3(2.2)) * 2.0, v_Color.a); }
)";

// ---------------------------------------------------------------------------
// Sky
// ---------------------------------------------------------------------------
inline const char* SkyFS = "#version 330 core\n" R"(
layout(std140) uniform CB0 {
    mat4 u_InverseViewProjection;
    vec4 u_CameraPos;
    vec4 u_SunDirection;
    vec4 u_SunColor;
    vec4 u_SkyZenith;
    vec4 u_SkyHorizon;
    vec4 u_SkyGround;
    vec4 u_SkyParams;   // x sun disk brightness
};
)" LAPIS_GLSL_SKY_FN R"(
in vec2 v_NDC;
out vec4 o_Color;
void main() {
    vec4 world = u_InverseViewProjection * vec4(v_NDC, 1.0, 1.0);
    vec3 dir = normalize(world.xyz / world.w - u_CameraPos.xyz);
    vec3 sky = SkyColor(dir);
    // Sun disk with limb darkening (HDR: bloom turns it into a glare).
    float c = dot(dir, normalize(-u_SunDirection.xyz));
    float disk = smoothstep(0.99955, 0.99985, c);
    float limb = 0.6 + 0.4 * sqrt(clamp((c - 0.99955) / 0.00045, 0.0, 1.0));
    sky += u_SunColor.rgb * disk * limb * u_SkyParams.x * step(-0.02, dir.y);
    o_Color = vec4(sky, 1.0);
}
)";

// ---------------------------------------------------------------------------
// Post processing
// ---------------------------------------------------------------------------
inline const char* SSAOFS = R"(
#version 330 core
layout(std140) uniform CB0 { mat4 u_Projection; mat4 u_InvProjection; vec4 u_Params; };
in vec2 v_UV;
uniform sampler2D t0;   // depth
out vec4 o_Color;
vec3 ViewPos(vec2 uv) {
    float d = texture(t0, uv).r;
    vec4 p = u_InvProjection * vec4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    return p.xyz / p.w;
}
// Interleaved gradient noise (no sin(): precise on every GPU, no banding).
float Hash(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
void main() {
    vec2 texel = u_Params.xy;
    float radius = u_Params.z;
    float depth = texture(t0, v_UV).r;
    if (depth >= 1.0) { o_Color = vec4(1.0); return; }
    vec3 P = ViewPos(v_UV);
    vec3 r = ViewPos(v_UV + vec2(texel.x, 0.0)) - P, l = P - ViewPos(v_UV - vec2(texel.x, 0.0));
    vec3 t = ViewPos(v_UV + vec2(0.0, texel.y)) - P, b = P - ViewPos(v_UV - vec2(0.0, texel.y));
    vec3 dx = abs(r.z) < abs(l.z) ? r : l;
    vec3 dy = abs(t.z) < abs(b.z) ? t : b;
    vec3 N = normalize(cross(dx, dy));
    if (dot(N, P) > 0.0) N = -N;
    float angle = Hash(gl_FragCoord.xy) * 6.2831853;
    vec3 rnd = vec3(cos(angle), sin(angle), 0.0);
    vec3 T = normalize(rnd - N * dot(rnd, N));
    vec3 B = cross(N, T);
    mat3 TBN = mat3(T, B, N);
    const int SAMPLES = 12;
    float occlusion = 0.0;
    for (int i = 0; i < SAMPLES; ++i) {
        float fi = float(i);
        float h1 = fract(fi * 0.618034 + 0.31), h2 = fract(fi * 0.381966 + 0.73);
        float phi = h1 * 6.2831853, cosT = sqrt(1.0 - h2), sinT = sqrt(h2);
        vec3 k = vec3(cos(phi) * sinT, sin(phi) * sinT, cosT);
        float scale = (fi + 1.0) / float(SAMPLES);
        k *= mix(0.1, 1.0, scale * scale);
        vec3 S = P + TBN * k * radius;
        vec4 clip = u_Projection * vec4(S, 1.0);
        vec2 suv = clip.xy / clip.w * 0.5 + 0.5;
        if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;
        float sceneZ = ViewPos(suv).z;
        float range = smoothstep(0.0, 1.0, radius / max(abs(P.z - sceneZ), 1e-4));
        occlusion += (sceneZ >= S.z + max(0.02 * radius, 0.004 * abs(P.z)) ? 1.0 : 0.0) * range;   // depth-relative bias: no self-occlusion on far, grazing floors
    }
    o_Color = vec4(vec3(1.0 - occlusion / float(SAMPLES)), 1.0);
}
)";

inline const char* BlurFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Texel; };
in vec2 v_UV;
uniform sampler2D t0;
out vec4 o_Color;
void main() {
    float sum = 0.0;
    for (int x = -2; x < 2; ++x)
        for (int y = -2; y < 2; ++y)
            sum += texture(t0, v_UV + (vec2(x, y) + 0.5) * u_Texel.xy).r;
    o_Color = vec4(vec3(sum / 16.0), 1.0);
}
)";

inline const char* BloomDownFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Params; };   // src texel, first pass, threshold
in vec2 v_UV;
uniform sampler2D t0;
out vec4 o_Color;
vec3 S(vec2 o) { return texture(t0, v_UV + o * u_Params.xy).rgb; }
float Luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
vec3 Prefilter(vec3 c) {
    float threshold = u_Params.w;
    float br = max(c.r, max(c.g, c.b));
    float knee = threshold * 0.5;
    float soft = clamp(br - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 1e-4);
    float contrib = max(soft, br - threshold) / max(br, 1e-4);
    return c * contrib;
}
vec3 Karis(vec3 a, vec3 b, vec3 c, vec3 d) {
    float wa = 1.0 / (1.0 + Luma(a)), wb = 1.0 / (1.0 + Luma(b)), wc = 1.0 / (1.0 + Luma(c)), wd = 1.0 / (1.0 + Luma(d));
    return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
}
void main() {
    vec3 a = S(vec2(-2, 2)), b = S(vec2(0, 2)), c = S(vec2(2, 2));
    vec3 d = S(vec2(-2, 0)), e = S(vec2(0, 0)), f = S(vec2(2, 0));
    vec3 g = S(vec2(-2, -2)), h = S(vec2(0, -2)), i = S(vec2(2, -2));
    vec3 j = S(vec2(-1, 1)), k = S(vec2(1, 1)), l = S(vec2(-1, -1)), m = S(vec2(1, -1));
    vec3 color;
    if (u_Params.z > 0.5) {
        color = Karis(j, k, l, m) * 0.5 + Karis(a, b, d, e) * 0.125 + Karis(b, c, e, f) * 0.125
              + Karis(d, e, g, h) * 0.125 + Karis(e, f, h, i) * 0.125;
        color = Prefilter(min(color, vec3(64.0)));
    } else {
        color = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;
    }
    o_Color = vec4(max(color, vec3(0.0)), 1.0);
}
)";

inline const char* BloomUpFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Texel; };
in vec2 v_UV;
uniform sampler2D t0;
out vec4 o_Color;
void main() {
    vec2 t = u_Texel.xy;
    vec3 c = texture(t0, v_UV).rgb * 4.0;
    c += (texture(t0, v_UV + vec2(-t.x, 0)).rgb + texture(t0, v_UV + vec2(t.x, 0)).rgb
        + texture(t0, v_UV + vec2(0, -t.y)).rgb + texture(t0, v_UV + vec2(0, t.y)).rgb) * 2.0;
    c += texture(t0, v_UV + vec2(-t.x, -t.y)).rgb + texture(t0, v_UV + vec2(t.x, -t.y)).rgb
       + texture(t0, v_UV + vec2(-t.x, t.y)).rgb + texture(t0, v_UV + vec2(t.x, t.y)).rgb;
    o_Color = vec4(c / 16.0, 1.0);
}
)";

inline const char* CompositeFS = R"(
#version 330 core
layout(std140) uniform CB0 { mat4 u_InvViewProj; mat4 u_PrevViewProj; vec4 u_A; vec4 u_B; vec4 u_C; vec4 u_D; vec4 u_E; };
in vec2 v_UV;
uniform sampler2D t0;   // HDR
uniform sampler2D t1;   // depth
uniform sampler2D t2;   // AO
uniform sampler2D t3;   // bloom
uniform sampler2D t4;   // adapted log2 luminance (1x1, auto exposure)
out vec4 o_Color;

vec3 Scene(vec2 uv) {
    float ca = u_C.x;
    if (ca <= 0.0) return texture(t0, uv).rgb;
    vec2 dir = (uv - 0.5) * ca * 0.012;
    return vec3(texture(t0, uv + dir).r, texture(t0, uv).g, texture(t0, uv - dir).b);
}
vec3 ACES(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
vec3 Uncharted(vec3 x) {
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}
vec3 Neutral(vec3 c) {
    const float start = 0.8 - 0.04, desat = 0.15;
    float x = min(c.r, min(c.g, c.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    c -= offset;
    float peak = max(c.r, max(c.g, c.b));
    if (peak < start) return c;
    float d = 1.0 - start;
    float newPeak = 1.0 - d * d / (peak + d - start);
    c *= newPeak / peak;
    float g = 1.0 - 1.0 / (desat * (peak - newPeak) + 1.0);
    return mix(c, vec3(newPeak), g);
}
vec3 Tonemap(vec3 c, int mode) {
    if (mode == 0) return ACES(c);
    if (mode == 1) return clamp(Neutral(c), 0.0, 1.0);
    if (mode == 2) return c / (1.0 + c);
    if (mode == 3) return clamp(Uncharted(c * 2.0) / Uncharted(vec3(11.2)), 0.0, 1.0);
    return clamp(c, 0.0, 1.0);
}
// Interleaved gradient noise (no sin(): precise on every GPU, no banding).
float Hash(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

void main() {
    float exposure = u_A.x, contrast = u_A.z, saturation = u_A.w;
    if (u_D.y > 0.5) {   // auto exposure: bring the metered average to the key value
        float avg = exp2(clamp(texelFetch(t4, ivec2(0), 0).r, u_E.x, u_E.y));
        exposure *= u_D.z / avg;
    }
    int tonemapper = int(u_A.y + 0.5);
    float temperature = u_B.x, gamma = u_B.y, vignette = u_B.z, grain = u_B.w;
    float bloomIntensity = u_C.y, aoIntensity = u_C.z, motionBlur = u_C.w;

    vec3 hdr = Scene(v_UV);
    if (motionBlur > 0.0) {
        float d = texture(t1, v_UV).r;
        vec4 world = u_InvViewProj * vec4(v_UV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
        world /= world.w;
        vec4 prev = u_PrevViewProj * world;
        vec2 prevUV = prev.xy / prev.w * 0.5 + 0.5;
        vec2 velocity = (v_UV - prevUV) * motionBlur;
        float len = length(velocity);
        if (len > 0.04) velocity *= 0.04 / len;
        if (len > 0.0005) {
            const int TAPS = 8;
            for (int i = 1; i < TAPS; ++i) hdr += Scene(v_UV - velocity * (float(i) / float(TAPS - 1) - 0.5));
            hdr /= float(TAPS);
        }
    }
    float ao = texture(t2, v_UV).r;
    hdr *= mix(1.0, pow(ao, max(aoIntensity, 1.0)), clamp(aoIntensity, 0.0, 1.0));
    hdr += texture(t3, v_UV).rgb * bloomIntensity * 0.25;
    hdr *= vec3(1.0 + 0.12 * temperature, 1.0, 1.0 - 0.12 * temperature);
    vec3 ldr = Tonemap(max(hdr * exposure, vec3(0.0)), tonemapper);
    ldr = pow(ldr, vec3(1.0 / gamma));
    float luma = dot(ldr, vec3(0.2126, 0.7152, 0.0722));
    ldr = mix(vec3(luma), ldr, saturation);
    ldr = (ldr - 0.5) * contrast + 0.5;
    vec2 q = v_UV - 0.5;
    ldr *= 1.0 - dot(q, q) * vignette * 1.2;
    if (grain > 0.0) ldr += (Hash(gl_FragCoord.xy + fract(u_D.x) * 113.0) - 0.5) * grain * 0.08;
    ldr = clamp(ldr, 0.0, 1.0);
    o_Color = vec4(ldr, dot(ldr, vec3(0.299, 0.587, 0.114)));
}
)";

// ---------------------------------------------------------------------------
// Auto exposure: log2 luminance of the scene (64x64, 16 taps per pixel) ->
// 8x8 block averages -> one center-weighted value, blended with last frame's.
// ---------------------------------------------------------------------------
inline const char* LumDownFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Params; };
uniform sampler2D t0;   // HDR scene
in vec2 v_UV;
out vec4 o_Color;
void main() {
    float sum = 0.0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec3 c = texture(t0, v_UV + (vec2(x, y) - 1.5) * u_Params.zw).rgb;
            sum += log2(max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-4));
        }
    o_Color = vec4(clamp(sum / 16.0, -16.0, 16.0));
}
)";
inline const char* LumAverageFS = R"(
#version 330 core
uniform sampler2D t0;   // 64x64 log2 luminance
out vec4 o_Color;
void main() {
    ivec2 base = ivec2(gl_FragCoord.xy) * 8;
    float sum = 0.0;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) sum += texelFetch(t0, base + ivec2(x, y), 0).r;
    o_Color = vec4(sum / 64.0);
}
)";
inline const char* LumAdaptFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Params; };
uniform sampler2D t0;   // 8x8 block averages
uniform sampler2D t1;   // last frame's adapted value (1x1)
out vec4 o_Color;
void main() {
    float sum = 0.0, weights = 0.0;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            vec2 d = (vec2(x, y) + 0.5) / 8.0 - 0.5;
            float w = 1.0 - 0.6 * min(length(d) * 2.0, 1.0);   // center-weighted metering
            sum += texelFetch(t0, ivec2(x, y), 0).r * w;
            weights += w;
        }
    float prev = texelFetch(t1, ivec2(0), 0).r;
    o_Color = vec4(mix(prev, sum / weights, u_Params.x));
}
)";

inline const char* FXAAFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Texel; };
in vec2 v_UV;
uniform sampler2D t0;
out vec4 o_Color;
void main() {
    const float REDUCE_MIN = 1.0 / 128.0, REDUCE_MUL = 1.0 / 8.0, SPAN_MAX = 8.0;
    vec2 tx = u_Texel.xy;
    float nw = texture(t0, v_UV + vec2(-1.0, -1.0) * tx).a;
    float ne = texture(t0, v_UV + vec2( 1.0, -1.0) * tx).a;
    float sw = texture(t0, v_UV + vec2(-1.0,  1.0) * tx).a;
    float se = texture(t0, v_UV + vec2( 1.0,  1.0) * tx).a;
    vec4  center = texture(t0, v_UV);
    float m = center.a;
    float lumaMin = min(m, min(min(nw, ne), min(sw, se)));
    float lumaMax = max(m, max(max(nw, ne), max(sw, se)));
    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125)) { o_Color = center; return; }
    vec2 dir = vec2(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * 0.25 * REDUCE_MUL, REDUCE_MIN);
    float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpMin, vec2(-SPAN_MAX), vec2(SPAN_MAX)) * tx;
    vec4 a = 0.5 * (texture(t0, v_UV + dir * (1.0 / 3.0 - 0.5)) + texture(t0, v_UV + dir * (2.0 / 3.0 - 0.5)));
    vec4 b = a * 0.5 + 0.25 * (texture(t0, v_UV - dir * 0.5) + texture(t0, v_UV + dir * 0.5));
    o_Color = (b.a < lumaMin || b.a > lumaMax) ? a : b;
}
)";

inline const char* UpscaleFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Params; };   // src size, mode
in vec2 v_UV;
uniform sampler2D t0;
out vec4 o_Color;
void main() {
    if (u_Params.z < 0.5) { o_Color = texture(t0, v_UV); return; }
    vec2 size = u_Params.xy;
    vec2 texel = 1.0 / size;
    vec2 pos = v_UV * size;
    vec2 tc = floor(pos - 0.5) + 0.5;
    vec2 f = pos - tc;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 off12 = w2 / w12;
    vec2 t0c = (tc - 1.0) * texel, t3c = (tc + 2.0) * texel, t12 = (tc + off12) * texel;
    vec4 c = vec4(0.0);
    c += texture(t0, vec2(t0c.x, t0c.y)) * w0.x * w0.y;
    c += texture(t0, vec2(t12.x, t0c.y)) * w12.x * w0.y;
    c += texture(t0, vec2(t3c.x, t0c.y)) * w3.x * w0.y;
    c += texture(t0, vec2(t0c.x, t12.y)) * w0.x * w12.y;
    c += texture(t0, vec2(t12.x, t12.y)) * w12.x * w12.y;
    c += texture(t0, vec2(t3c.x, t12.y)) * w3.x * w12.y;
    c += texture(t0, vec2(t0c.x, t3c.y)) * w0.x * w3.y;
    c += texture(t0, vec2(t12.x, t3c.y)) * w12.x * w3.y;
    c += texture(t0, vec2(t3c.x, t3c.y)) * w3.x * w3.y;
    vec4 a = texture(t0, tc * texel), b = texture(t0, (tc + vec2(1, 0)) * texel);
    vec4 d = texture(t0, (tc + vec2(0, 1)) * texel), e = texture(t0, (tc + vec2(1, 1)) * texel);
    o_Color = clamp(c, min(min(a, b), min(d, e)), max(max(a, b), max(d, e)));
}
)";

inline const char* SharpenFS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Params; };   // texel, sharpness
in vec2 v_UV;
uniform sampler2D t0;
out vec4 o_Color;
void main() {
    vec2 tx = u_Params.xy;
    vec3 c = texture(t0, v_UV).rgb;
    vec3 n = texture(t0, v_UV + vec2(0.0, -tx.y)).rgb;
    vec3 s = texture(t0, v_UV + vec2(0.0,  tx.y)).rgb;
    vec3 e = texture(t0, v_UV + vec2( tx.x, 0.0)).rgb;
    vec3 w = texture(t0, v_UV + vec2(-tx.x, 0.0)).rgb;
    vec3 mn = min(c, min(min(n, s), min(e, w)));
    vec3 mx = max(c, max(max(n, s), max(e, w)));
    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
    vec3 wgt = -amp * mix(0.125, 0.2, u_Params.z);
    vec3 result = (c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt);
    o_Color = vec4(clamp(result, 0.0, 1.0), 1.0);
}
)";

// ---------------------------------------------------------------------------
// UI (SDF text + rounded rects)
// ---------------------------------------------------------------------------
inline const char* UIVS = R"(
#version 330 core
layout(std140) uniform CB0 { vec4 u_Screen; };
layout(location = 0) in vec2 a_Pos;
layout(location = 1) in vec2 a_UV;
layout(location = 2) in vec4 a_Color;
layout(location = 3) in vec4 a_Rect;
layout(location = 4) in vec4 a_Params;
layout(location = 5) in vec4 a_Clip;
out vec2 v_UV;
out vec4 v_Color;
out vec4 v_Rect;
out vec4 v_Params;
out vec4 v_Clip;
out vec2 v_Pixel;
void main() {
    v_UV = a_UV;
    v_Clip = a_Clip;
    v_Pixel = a_Pos;
    v_Color = a_Color;
    v_Rect = a_Rect;
    v_Params = a_Params;
    gl_Position = vec4(a_Pos.x / u_Screen.x * 2.0 - 1.0, 1.0 - a_Pos.y / u_Screen.y * 2.0, 0.0, 1.0);
}
)";
inline const char* UIFS = R"(
#version 330 core
in vec2 v_UV;
in vec4 v_Color;
in vec4 v_Rect;
in vec4 v_Params;
in vec4 v_Clip;
in vec2 v_Pixel;
uniform sampler2D t0;   // font atlas (R8)
uniform sampler2D t1;   // icon atlas (RGBA)
out vec4 o_Color;
float RoundedBox(vec2 p, vec2 halfSize, float r) {
    vec2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
void main() {
    if (v_Pixel.x < v_Clip.x || v_Pixel.y < v_Clip.y || v_Pixel.x >= v_Clip.z || v_Pixel.y >= v_Clip.w) discard;
    float mode = v_Params.y;
    if (mode > 3.5) { o_Color = texture(t1, v_UV) * v_Color; return; }
    float alpha;
    if (mode < 0.5) {
        float d = texture(t0, v_UV).r;
        // Edge shifted slightly outward: small UI text reads a little heavier,
        // like hinted text in other editors.
        float w = max(fwidth(d) * 0.75, 0.0001);
        alpha = smoothstep(0.5 - w * 1.3, 0.5 + w * 0.7, d);
    } else {
        vec2 halfSize = v_Rect.zw * 0.5;
        float r = min(v_Params.x, min(halfSize.x, halfSize.y));
        float dist = RoundedBox(v_Rect.xy - halfSize, halfSize, r);
        if (mode < 1.5) alpha = clamp(0.5 - dist, 0.0, 1.0);
        else if (mode < 2.5) alpha = clamp(0.5 - dist, 0.0, 1.0) * clamp(dist + v_Params.z + 0.5, 0.0, 1.0);
        else { float soft = max(v_Params.z, 0.001); alpha = 1.0 - smoothstep(-soft, soft, dist); }
    }
    o_Color = vec4(v_Color.rgb, v_Color.a * alpha);
}
)";

} // namespace GLSL
