// HLSL (Shader Model 5.1) versions of the built-in shaders, included by
// ShaderLibrary.cpp. Compiled at runtime by the D3D12 backend with entry
// points VSMain / PSMain. Must stay in sync with GLSL.inl.

namespace HLSL {

#define LAPIS_HLSL_PRELUDE R"(
SamplerState           sLinearClamp : register(s0);
SamplerState           sLinearWrap  : register(s1);
SamplerState           sPointClamp  : register(s2);
SamplerState           sAniso       : register(s3);
SamplerComparisonState sShadow      : register(s4);

// OpenGL clip space (z -1..1) -> D3D (z 0..1). Projection matrices are shared.
float4 ClipFix(float4 p) { p.z = (p.z + p.w) * 0.5; return p; }
// Render targets: logical uv has (0,0) at the bottom (like OpenGL); D3D rows start at the top.
float2 RTUV(float2 uv) { return float2(uv.x, 1.0 - uv.y); }

struct FSOut {
    float4 Pos : SV_Position;
    float2 UV  : TEXCOORD0;
    float2 NDC : TEXCOORD1;
};
FSOut Fullscreen(uint id) {
    FSOut o;
    float2 p = float2((float)((id << 1) & 2), (float)(id & 2));
    o.UV = p;
    o.NDC = p * 2.0 - 1.0;
    o.Pos = float4(o.NDC, 1.0, 1.0);   // far plane (z = w stays 1 after ClipFix)
    return o;
}
)"

#define LAPIS_HLSL_FULLSCREEN_VS R"(
FSOut VSMain(uint id : SV_VertexID) { return Fullscreen(id); }
)"

// ---------------------------------------------------------------------------
// Lit
// ---------------------------------------------------------------------------
// Sky model shared by Lit and Sky (same as GLSL LAPIS_GLSL_SKY_FN).
#define LAPIS_HLSL_SKY_FN R"(
float SunNight(float3 s) { return clamp(s.y * 3.0 + 0.85, 0.06, 1.0); }
float3 SkyColor(float3 d) {
    float3 s = normalize(-u_SunDirection.xyz);
    float h = d.y;
    float3 sky = h > 0.0 ? lerp(u_SkyHorizon.rgb, u_SkyZenith.rgb, pow(abs(h), 0.3))
                         : lerp(u_SkyHorizon.rgb, u_SkyGround.rgb, pow(min(-h * 3.0, 1.0), 0.5));
    float toward = max(dot(d, s), 0.0);
    float low = saturate(1.0 - s.y * 3.0) * saturate(s.y * 8.0 + 1.0);
    float band = pow(1.0 - min(abs(h), 1.0), 5.0);
    float3 warm = float3(1.0, 0.42, 0.16) * dot(u_SkyHorizon.rgb, (float3)0.333) * 1.8;
    sky = lerp(sky, warm, low * band * (0.25 + 0.75 * toward * toward));
    sky *= SunNight(s);
    sky += u_SunColor.rgb * (pow(toward, 6.0) * 0.035 + pow(toward, 48.0) * 0.12) * step(-0.1, h);
    return sky;
}
)"

inline const char* Lit = LAPIS_HLSL_PRELUDE R"(
struct PointLight { float4 PositionRange; float4 Color; };
cbuffer CB0 : register(b0) {
    float4x4 u_ViewProjection;
    float4x4 u_LightSpace[4];
    float4 u_CascadeSplits;
    float4 u_CascadeTexel;
    float4 u_CascadeBias;
    float4 u_CameraPos;
    float4 u_CameraForward;
    float4 u_SunDirection;
    float4 u_SunColor;
    float4 u_AmbientSky;
    float4 u_AmbientGround;
    float4 u_FogColorDensity;
    float4 u_FogParams;
    float4 u_SkyZenith;
    float4 u_SkyHorizon;
    float4 u_SkyGround;
    float4 u_Params;
    float4 u_LightCount;
    PointLight u_Lights[16];
};
cbuffer CB1 : register(b1) {
    float4 u_Albedo;
    float4 u_EmissiveMetallic;
    float4 u_MaterialParams;   // roughness, unlit, tiling.xy
    float4 u_MaterialMaps;     // normal map scale (0 = none), occlusion strength, alpha cutoff (0 = off), two-sided
};
Texture2D t0 : register(t0);   // albedo (sRGB)
Texture2D t1 : register(t1);   // shadow atlas (depth)
Texture2D t2 : register(t2);   // normal map (tangent space, linear)
Texture2D t3 : register(t3);   // metallic-roughness (G roughness, B metallic)
Texture2D t4 : register(t4);   // ambient occlusion (R)
Texture2D t5 : register(t5);   // emissive (sRGB)

struct VSIn {
    float3 Position : ATTRIB0;
    float3 Normal   : ATTRIB1;
    float2 UV       : ATTRIB2;
    float4 R0       : ATTRIB3;   // model matrix rows 0-2 (per instance)
    float4 R1       : ATTRIB4;
    float4 R2       : ATTRIB5;
    float4 Tint     : ATTRIB7;   // RGBA8 (per instance)
    float4 Color    : ATTRIB8;   // per vertex
};
struct VSOut {
    float4 Pos        : SV_Position;
    float3 WorldPos   : TEXCOORD0;
    float3 Normal     : TEXCOORD1;
    float2 UV         : TEXCOORD2;
    float4 Tint       : TEXCOORD3;
};

VSOut VSMain(VSIn i) {
    VSOut o;
    float4 p = float4(i.Position, 1.0);
    float4 world = float4(dot(i.R0, p), dot(i.R1, p), dot(i.R2, p), 1.0);
    // Normal matrix = inverse-transpose of the upper 3x3 (cofactors, sign of det kept).
    float3 a = float3(i.R0.x, i.R1.x, i.R2.x), b = float3(i.R0.y, i.R1.y, i.R2.y), c = float3(i.R0.z, i.R1.z, i.R2.z);
    float det = dot(a, cross(b, c));
    float3 n = cross(b, c) * i.Normal.x + cross(c, a) * i.Normal.y + cross(a, b) * i.Normal.z;
    o.Normal = det < 0.0 ? -n : n;
    o.WorldPos = world.xyz;
    o.UV = i.UV * u_MaterialParams.zw;
    o.Tint = i.Tint * i.Color;
    o.Pos = ClipFix(mul(u_ViewProjection, world));
    return o;
}

static const float PI = 3.14159265;

// Normal mapping without vertex tangents (see GLSL.inl PerturbNormal): the
// explicit solve does not depend on the screen's y direction.
float3 PerturbNormal(float3 N, float3 p, float2 uv, float3 tn) {
    float3 dp1 = ddx(p), dp2 = ddy(p);
    float2 duv1 = ddx(uv), duv2 = ddy(uv);
    float det = duv1.x * duv2.y - duv2.x * duv1.y;
    float s = det < 0.0 ? -1.0 : 1.0;
    float3 T = (dp1 * duv2.y - dp2 * duv1.y) * s;
    float3 B = (dp2 * duv1.x - dp1 * duv2.x) * s;
    T -= N * dot(N, T);
    B -= N * dot(N, B);
    float invmax = rsqrt(max(max(dot(T, T), dot(B, B)), 1e-24));
    return normalize(T * invmax * tn.x + B * invmax * tn.y + N * tn.z);
}
)" LAPIS_HLSL_SKY_FN R"(

float CascadeShadow(int c, float3 worldPos, float3 N, float NdotL) {
    float3 offsetPos = worldPos + N * u_CascadeTexel[c] * (1.5 - NdotL * 0.5);
    float4 ls = mul(u_LightSpace[c], float4(offsetPos, 1.0));
    float3 p = ls.xyz / ls.w * 0.5 + 0.5;
    if (p.z > 1.0) return 1.0;
    float2 cell = float2((float)(c % 2), c < 2 ? 0.5 : 0.0);
    float texel = u_Params.y;
    int r = (int)(u_Params.w + 0.5);
    float margin = ((float)r + 1.0) * texel;
    float2 lo = cell + margin, hi = cell + 0.5 - margin;
    float2 uv = cell + saturate(p.xy) * 0.5;
    float depth = p.z - u_CascadeBias[c] * (2.0 - NdotL);
    float lit = 0.0;
    [loop] for (int x = -r; x <= r; ++x)
        [loop] for (int y = -r; y <= r; ++y)
            lit += t1.SampleCmpLevelZero(sShadow, RTUV(clamp(uv + float2(x, y) * texel, lo, hi)), depth);
    float n = (float)(2 * r + 1);
    return lit / (n * n);
}

float SunShadow(float3 worldPos, float3 N, float NdotL) {
    if (u_Params.z < 0.5) return 1.0;
    float depth = dot(worldPos - u_CameraPos.xyz, u_CameraForward.xyz);
    int count = (int)(u_CameraForward.w + 0.5);
    float maxDist = u_CameraPos.w;
    if (depth > maxDist) return 1.0;
    int c = 0;
    [unroll] for (int i = 0; i < 4; ++i) { if (i < count && depth > u_CascadeSplits[i]) c = i + 1; }
    if (c >= count) return 1.0;
    float s = CascadeShadow(c, worldPos, N, NdotL);
    float end = u_CascadeSplits[c];
    float start = c > 0 ? u_CascadeSplits[c - 1] : 0.0;
    float blend = saturate((depth - (end - (end - start) * 0.12)) / max((end - start) * 0.12, 1e-3));
    if (blend > 0.0 && c + 1 < count) s = lerp(s, CascadeShadow(c + 1, worldPos, N, NdotL), blend);
    float fade = saturate((maxDist - depth) / (maxDist * 0.1));
    return lerp(1.0, s, fade);
}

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
float3 F_Schlick(float3 F0, float VoH) { return F0 + (1.0 - F0) * pow(1.0 - VoH, 5.0); }

float3 Shade(float3 N, float3 V, float3 L, float3 radiance, float3 albedo, float roughness, float metallic) {
    float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return (float3)0.0;
    float3 H = normalize(L + V);
    float NoV = max(dot(N, V), 1e-4);
    float NoH = max(dot(N, H), 0.0);
    float a = max(roughness * roughness, 0.002);
    float3 F0 = lerp((float3)0.04, albedo, metallic);
    float3 F = F_Schlick(F0, max(dot(V, H), 0.0));
    float3 spec = D_GGX(NoH, a) * V_SmithGGX(NoV, NoL, a) * F;
    float3 diffuse = (1.0 - F) * (1.0 - metallic) * albedo / PI;
    return (diffuse + spec) * radiance * NoL;
}

float3 Irradiance(float3 n) {
    float3 up = lerp(u_SkyHorizon.rgb, u_SkyZenith.rgb, 0.55);
    float3 down = u_SkyGround.rgb * 0.6 + u_SkyHorizon.rgb * 0.15;
    float3 irr = lerp(down, up, smoothstep(-1.0, 1.0, n.y)) + u_SkyHorizon.rgb * 0.2 * (1.0 - abs(n.y));
    return irr * SunNight(normalize(-u_SunDirection.xyz));
}
float3 EnvBRDFApprox(float3 F0, float roughness, float NoV) {
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    float2 AB = float2(-1.04, 1.04) * a004 + r.zw;
    return F0 * AB.x + AB.y;
}

float4 PSMain(VSOut i, bool front : SV_IsFrontFace) : SV_Target {
    // Every texture fetch and derivative happens before a possible discard.
    float4 tex = t0.Sample(sAniso, i.UV);
    float4 mr = t3.Sample(sAniso, i.UV);
    float ao = lerp(1.0, t4.Sample(sAniso, i.UV).r, u_MaterialMaps.y);
    float3 emissive = u_EmissiveMetallic.rgb * t5.Sample(sAniso, i.UV).rgb;
    float3 albedo = pow(abs(u_Albedo.rgb * i.Tint.rgb), (float3)2.2) * tex.rgb;
    float alpha = u_Albedo.a * i.Tint.a * tex.a;
    float3 N = normalize(i.Normal);
    if (!front) N = -N;
    if (u_MaterialMaps.x != 0.0) {
        float3 tn = t2.Sample(sAniso, i.UV).xyz * 2.0 - 1.0;
        tn.xy *= u_MaterialMaps.x;
        N = PerturbNormal(N, i.WorldPos, i.UV, normalize(tn));
    }
    if (alpha < u_MaterialMaps.z) discard;   // masked (cut-out) materials
    if (u_MaterialParams.y > 0.5) return float4(albedo + emissive, alpha);
    float roughness = clamp(u_MaterialParams.x * mr.g, 0.045, 1.0);
    float metallic = saturate(u_EmissiveMetallic.w * mr.b);

    float3 V = normalize(u_CameraPos.xyz - i.WorldPos);
    float3 L = normalize(-u_SunDirection.xyz);
    float NoL = max(dot(N, L), 0.0);
    float shadow = NoL > 0.0 ? SunShadow(i.WorldPos, N, NoL) : 0.0;
    float3 color = Shade(N, V, L, u_SunColor.rgb, albedo, roughness, metallic) * shadow;

    int count = (int)(u_LightCount.x + 0.5);
    [loop] for (int k = 0; k < count; ++k) {
        float3 toLight = u_Lights[k].PositionRange.xyz - i.WorldPos;
        float d = length(toLight);
        float window = saturate(1.0 - pow(d / u_Lights[k].PositionRange.w, 4.0));
        float atten = window * window / (d * d + 1.0);
        color += Shade(N, V, toLight / max(d, 1e-4), u_Lights[k].Color.rgb * atten, albedo, roughness, metallic);
    }

    float NoV = max(dot(N, V), 1e-4);
    float3 F0 = lerp((float3)0.04, albedo, metallic);
    float3 specColor = EnvBRDFApprox(F0, roughness, NoV);
    color += Irradiance(N) * albedo * (1.0 - metallic) * u_AmbientSky.w * ao;
    float3 R = reflect(-V, N);
    float3 env = lerp(SkyColor(R), Irradiance(R), smoothstep(0.0, 0.8, roughness));
    float occlusion = lerp(0.35, 1.0, shadow) * saturate(1.0 + dot(R, N));
    color += env * specColor * u_Params.x * lerp(1.0, occlusion, 1.0 - roughness * 0.5) * ao;
    color += emissive;

    float3 toPixel = i.WorldPos - u_CameraPos.xyz;
    float dist = length(toPixel);
    float3 vdir = toPixel / max(dist, 1e-4);
    float base = 1.0 - exp(-pow(dist * u_FogColorDensity.w, 2.0));
    float heightAtt = exp(-max(i.WorldPos.y - u_FogParams.y, 0.0) * u_FogParams.x);
    float fog = saturate(base * lerp(1.0, heightAtt, 0.75));
    float3 fogColor = SkyColor(normalize(float3(vdir.x, max(vdir.y, 0.0) * 0.25 + 0.02, vdir.z)));
    fogColor += u_SunColor.rgb * pow(max(dot(vdir, L), 0.0), 8.0) * u_FogParams.z;
    color = lerp(color, fogColor, fog);
    return float4(color, alpha);
}
)";

// ---------------------------------------------------------------------------
// Shadow depth, debug lines, sky
// ---------------------------------------------------------------------------
inline const char* Shadow = LAPIS_HLSL_PRELUDE R"(
cbuffer CB0 : register(b0) { float4x4 u_LightSpace; };
struct VSIn {
    float3 Position : ATTRIB0;
    float4 R0 : ATTRIB3; float4 R1 : ATTRIB4; float4 R2 : ATTRIB5;   // model matrix rows
};
float4 VSMain(VSIn i) : SV_Position {
    float4 p = float4(i.Position, 1.0);
    float4 world = float4(dot(i.R0, p), dot(i.R1, p), dot(i.R2, p), 1.0);
    return ClipFix(mul(u_LightSpace, world));
}
void PSMain() {}
)";

inline const char* ShadowMasked = LAPIS_HLSL_PRELUDE R"(
cbuffer CB0 : register(b0) { float4x4 u_LightSpace; };
cbuffer CB1 : register(b1) { float4 u_Albedo; float4 u_EmissiveMetallic; float4 u_MaterialParams; float4 u_MaterialMaps; };
Texture2D t0 : register(t0);
struct VSIn {
    float3 Position : ATTRIB0;
    float3 Normal   : ATTRIB1;
    float2 UV       : ATTRIB2;
    float4 R0 : ATTRIB3; float4 R1 : ATTRIB4; float4 R2 : ATTRIB5;   // model matrix rows
    float4 Tint     : ATTRIB7;
    float4 Color    : ATTRIB8;
};
struct VSOut { float4 Pos : SV_Position; float2 UV : TEXCOORD0; float Alpha : TEXCOORD1; };
VSOut VSMain(VSIn i) {
    VSOut o;
    float4 p = float4(i.Position, 1.0);
    float4 world = float4(dot(i.R0, p), dot(i.R1, p), dot(i.R2, p), 1.0);
    o.UV = i.UV * u_MaterialParams.zw;
    o.Alpha = u_Albedo.a * i.Tint.a * i.Color.a;
    o.Pos = ClipFix(mul(u_LightSpace, world));
    return o;
}
void PSMain(VSOut i) { if (t0.Sample(sAniso, i.UV).a * i.Alpha < u_MaterialMaps.z) discard; }
)";

inline const char* Line = LAPIS_HLSL_PRELUDE R"(
cbuffer CB0 : register(b0) { float4x4 u_ViewProjection; };
struct VSIn { float3 Position : ATTRIB0; float4 Color : ATTRIB1; };
struct VSOut { float4 Pos : SV_Position; float4 Color : COLOR0; };
VSOut VSMain(VSIn i) {
    VSOut o;
    o.Color = i.Color;
    o.Pos = ClipFix(mul(u_ViewProjection, float4(i.Position, 1.0)));
    return o;
}
float4 PSMain(VSOut i) : SV_Target { return float4(pow(abs(i.Color.rgb), (float3)2.2) * 2.0, i.Color.a); }
)";

inline const char* Sky = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) {
    float4x4 u_InverseViewProjection;
    float4 u_CameraPos;
    float4 u_SunDirection;
    float4 u_SunColor;
    float4 u_SkyZenith;
    float4 u_SkyHorizon;
    float4 u_SkyGround;
    float4 u_SkyParams;
};
)" LAPIS_HLSL_SKY_FN R"(
float4 PSMain(FSOut i) : SV_Target {
    float4 world = mul(u_InverseViewProjection, float4(i.NDC, 1.0, 1.0));
    float3 dir = normalize(world.xyz / world.w - u_CameraPos.xyz);
    float3 sky = SkyColor(dir);
    float c = dot(dir, normalize(-u_SunDirection.xyz));
    float disk = smoothstep(0.99955, 0.99985, c);
    float limb = 0.6 + 0.4 * sqrt(saturate((c - 0.99955) / 0.00045));
    sky += u_SunColor.rgb * disk * limb * u_SkyParams.x * step(-0.02, dir.y);
    return float4(sky, 1.0);
}
)";

// ---------------------------------------------------------------------------
// Post processing (all inputs are render targets -> sampled through RTUV)
// ---------------------------------------------------------------------------
inline const char* SSAO = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4x4 u_Projection; float4x4 u_InvProjection; float4 u_Params; };
Texture2D t0 : register(t0);   // depth
float3 ViewPos(float2 uv) {
    float d = t0.SampleLevel(sPointClamp, RTUV(uv), 0).r;
    float4 p = mul(u_InvProjection, float4(uv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0));
    return p.xyz / p.w;
}
float Hash(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }
float4 PSMain(FSOut i) : SV_Target {
    float2 texel = u_Params.xy;
    float radius = u_Params.z;
    float depth = t0.SampleLevel(sPointClamp, RTUV(i.UV), 0).r;
    if (depth >= 1.0) return (float4)1.0;
    float3 P = ViewPos(i.UV);
    float3 r = ViewPos(i.UV + float2(texel.x, 0.0)) - P, l = P - ViewPos(i.UV - float2(texel.x, 0.0));
    float3 t = ViewPos(i.UV + float2(0.0, texel.y)) - P, b = P - ViewPos(i.UV - float2(0.0, texel.y));
    float3 dx = abs(r.z) < abs(l.z) ? r : l;
    float3 dy = abs(t.z) < abs(b.z) ? t : b;
    float3 N = normalize(cross(dx, dy));
    if (dot(N, P) > 0.0) N = -N;
    float angle = Hash(i.Pos.xy) * 6.2831853;
    float3 rnd = float3(cos(angle), sin(angle), 0.0);
    float3 T = normalize(rnd - N * dot(rnd, N));
    float3 B = cross(N, T);
    const int SAMPLES = 12;
    float occlusion = 0.0;
    [loop] for (int s = 0; s < SAMPLES; ++s) {
        float fi = (float)s;
        float h1 = frac(fi * 0.618034 + 0.31), h2 = frac(fi * 0.381966 + 0.73);
        float phi = h1 * 6.2831853, cosT = sqrt(1.0 - h2), sinT = sqrt(h2);
        float3 k = float3(cos(phi) * sinT, sin(phi) * sinT, cosT);
        float scale = (fi + 1.0) / (float)SAMPLES;
        k *= lerp(0.1, 1.0, scale * scale);
        float3 S = P + (T * k.x + B * k.y + N * k.z) * radius;
        float4 clip = mul(u_Projection, float4(S, 1.0));
        float2 suv = clip.xy / clip.w * 0.5 + 0.5;
        if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;
        float sceneZ = ViewPos(suv).z;
        float range = smoothstep(0.0, 1.0, radius / max(abs(P.z - sceneZ), 1e-4));
        occlusion += (sceneZ >= S.z + max(0.02 * radius, 0.004 * abs(P.z)) ? 1.0 : 0.0) * range;
    }
    return float4((float3)(1.0 - occlusion / (float)SAMPLES), 1.0);
}
)";

inline const char* Blur = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Texel; };
Texture2D t0 : register(t0);
float4 PSMain(FSOut i) : SV_Target {
    float sum = 0.0;
    [unroll] for (int x = -2; x < 2; ++x)
        [unroll] for (int y = -2; y < 2; ++y)
            sum += t0.SampleLevel(sLinearClamp, RTUV(i.UV + (float2(x, y) + 0.5) * u_Texel.xy), 0).r;
    return float4((float3)(sum / 16.0), 1.0);
}
)";

inline const char* BloomDown = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Params; };
Texture2D t0 : register(t0);
static float2 g_UV;
float3 S(float2 o) { return t0.SampleLevel(sLinearClamp, RTUV(g_UV + o * u_Params.xy), 0).rgb; }
float Luma(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float3 Prefilter(float3 c) {
    float threshold = u_Params.w;
    float br = max(c.r, max(c.g, c.b));
    float knee = threshold * 0.5;
    float soft = clamp(br - threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee + 1e-4);
    float contrib = max(soft, br - threshold) / max(br, 1e-4);
    return c * contrib;
}
float3 Karis(float3 a, float3 b, float3 c, float3 d) {
    float wa = 1.0 / (1.0 + Luma(a)), wb = 1.0 / (1.0 + Luma(b)), wc = 1.0 / (1.0 + Luma(c)), wd = 1.0 / (1.0 + Luma(d));
    return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
}
float4 PSMain(FSOut i) : SV_Target {
    g_UV = i.UV;
    float3 a = S(float2(-2, 2)), b = S(float2(0, 2)), c = S(float2(2, 2));
    float3 d = S(float2(-2, 0)), e = S(float2(0, 0)), f = S(float2(2, 0));
    float3 g = S(float2(-2, -2)), h = S(float2(0, -2)), k = S(float2(2, -2));
    float3 j = S(float2(-1, 1)), m = S(float2(1, 1)), l = S(float2(-1, -1)), n = S(float2(1, -1));
    float3 color;
    if (u_Params.z > 0.5) {
        color = Karis(j, m, l, n) * 0.5 + Karis(a, b, d, e) * 0.125 + Karis(b, c, e, f) * 0.125
              + Karis(d, e, g, h) * 0.125 + Karis(e, f, h, k) * 0.125;
        color = Prefilter(min(color, (float3)64.0));
    } else {
        color = e * 0.125 + (a + c + g + k) * 0.03125 + (b + d + f + h) * 0.0625 + (j + m + l + n) * 0.125;
    }
    return float4(max(color, (float3)0.0), 1.0);
}
)";

inline const char* BloomUp = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Texel; };
Texture2D t0 : register(t0);
float3 S(float2 uv) { return t0.SampleLevel(sLinearClamp, RTUV(uv), 0).rgb; }
float4 PSMain(FSOut i) : SV_Target {
    float2 t = u_Texel.xy;
    float3 c = S(i.UV) * 4.0;
    c += (S(i.UV + float2(-t.x, 0)) + S(i.UV + float2(t.x, 0)) + S(i.UV + float2(0, -t.y)) + S(i.UV + float2(0, t.y))) * 2.0;
    c += S(i.UV + float2(-t.x, -t.y)) + S(i.UV + float2(t.x, -t.y)) + S(i.UV + float2(-t.x, t.y)) + S(i.UV + float2(t.x, t.y));
    return float4(c / 16.0, 1.0);
}
)";

inline const char* Composite = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4x4 u_InvViewProj; float4x4 u_PrevViewProj; float4 u_A; float4 u_B; float4 u_C; float4 u_D; float4 u_E; };
Texture2D t0 : register(t0);   // HDR
Texture2D t1 : register(t1);   // depth
Texture2D t2 : register(t2);   // AO
Texture2D t3 : register(t3);   // bloom
Texture2D t4 : register(t4);   // adapted log2 luminance (1x1, auto exposure)
float3 Tex0(float2 uv) { return t0.SampleLevel(sLinearClamp, RTUV(uv), 0).rgb; }
float3 Scene(float2 uv) {
    float ca = u_C.x;
    if (ca <= 0.0) return Tex0(uv);
    float2 dir = (uv - 0.5) * ca * 0.012;
    return float3(Tex0(uv + dir).r, Tex0(uv).g, Tex0(uv - dir).b);
}
float3 ACES(float3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}
float3 Uncharted(float3 x) {
    const float A = 0.15, B = 0.50, C = 0.10, D = 0.20, E = 0.02, F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}
float3 Neutral(float3 c) {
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
    return lerp(c, (float3)newPeak, g);
}
float3 Tonemap(float3 c, int mode) {
    if (mode == 0) return ACES(c);
    if (mode == 1) return saturate(Neutral(c));
    if (mode == 2) return c / (1.0 + c);
    if (mode == 3) return saturate(Uncharted(c * 2.0) / Uncharted((float3)11.2));
    return saturate(c);
}
float Hash(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }

float4 PSMain(FSOut i) : SV_Target {
    float exposure = u_A.x, contrast = u_A.z, saturation = u_A.w;
    if (u_D.y > 0.5) {   // auto exposure: bring the metered average to the key value
        float avg = exp2(clamp(t4.Load(int3(0, 0, 0)).r, u_E.x, u_E.y));
        exposure *= u_D.z / avg;
    }
    int tonemapper = (int)(u_A.y + 0.5);
    float temperature = u_B.x, gamma = u_B.y, vignette = u_B.z, grain = u_B.w;
    float bloomIntensity = u_C.y, aoIntensity = u_C.z, motionBlur = u_C.w;

    float3 hdr = Scene(i.UV);
    if (motionBlur > 0.0) {
        float d = t1.SampleLevel(sPointClamp, RTUV(i.UV), 0).r;
        float4 world = mul(u_InvViewProj, float4(i.UV * 2.0 - 1.0, d * 2.0 - 1.0, 1.0));
        world /= world.w;
        float4 prev = mul(u_PrevViewProj, world);
        float2 prevUV = prev.xy / prev.w * 0.5 + 0.5;
        float2 velocity = (i.UV - prevUV) * motionBlur;
        float len = length(velocity);
        if (len > 0.04) velocity *= 0.04 / len;
        if (len > 0.0005) {
            const int TAPS = 8;
            [unroll] for (int k = 1; k < TAPS; ++k) hdr += Scene(i.UV - velocity * ((float)k / (float)(TAPS - 1) - 0.5));
            hdr /= (float)TAPS;
        }
    }
    float ao = t2.SampleLevel(sLinearClamp, RTUV(i.UV), 0).r;
    hdr *= lerp(1.0, pow(abs(ao), max(aoIntensity, 1.0)), saturate(aoIntensity));
    hdr += t3.SampleLevel(sLinearClamp, RTUV(i.UV), 0).rgb * bloomIntensity * 0.25;
    hdr *= float3(1.0 + 0.12 * temperature, 1.0, 1.0 - 0.12 * temperature);
    float3 ldr = Tonemap(max(hdr * exposure, (float3)0.0), tonemapper);
    ldr = pow(abs(ldr), (float3)(1.0 / gamma));
    float luma = dot(ldr, float3(0.2126, 0.7152, 0.0722));
    ldr = lerp((float3)luma, ldr, saturation);
    ldr = (ldr - 0.5) * contrast + 0.5;
    float2 q = i.UV - 0.5;
    ldr *= 1.0 - dot(q, q) * vignette * 1.2;
    if (grain > 0.0) ldr += (Hash(i.Pos.xy + frac(u_D.x) * 113.0) - 0.5) * grain * 0.08;
    ldr = saturate(ldr);
    return float4(ldr, dot(ldr, float3(0.299, 0.587, 0.114)));
}
)";

// Auto exposure (see GLSL.inl).
inline const char* LumDown = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Params; };
Texture2D t0 : register(t0);
float4 PSMain(FSOut i) : SV_Target {
    float sum = 0.0;
    [unroll] for (int y = 0; y < 4; ++y)
        [unroll] for (int x = 0; x < 4; ++x) {
            float3 c = t0.Sample(sLinearClamp, RTUV(i.UV + (float2(x, y) - 1.5) * u_Params.zw)).rgb;
            sum += log2(max(dot(c, float3(0.2126, 0.7152, 0.0722)), 1e-4));
        }
    return (float4)clamp(sum / 16.0, -16.0, 16.0);
}
)";
inline const char* LumAverage = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
Texture2D t0 : register(t0);
float4 PSMain(FSOut i) : SV_Target {
    int2 base = int2(i.Pos.xy) * 8;
    float sum = 0.0;
    [unroll] for (int y = 0; y < 8; ++y)
        [unroll] for (int x = 0; x < 8; ++x) sum += t0.Load(int3(base + int2(x, y), 0)).r;
    return (float4)(sum / 64.0);
}
)";
inline const char* LumAdapt = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Params; };
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
float4 PSMain(FSOut i) : SV_Target {
    float sum = 0.0, weights = 0.0;
    [unroll] for (int y = 0; y < 8; ++y)
        [unroll] for (int x = 0; x < 8; ++x) {
            float2 d = (float2(x, y) + 0.5) / 8.0 - 0.5;
            float w = 1.0 - 0.6 * min(length(d) * 2.0, 1.0);
            sum += t0.Load(int3(x, y, 0)).r * w;
            weights += w;
        }
    float prev = t1.Load(int3(0, 0, 0)).r;
    return (float4)lerp(prev, sum / weights, u_Params.x);
}
)";

inline const char* FXAA = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Texel; };
Texture2D t0 : register(t0);
float4 T(float2 uv) { return t0.SampleLevel(sLinearClamp, RTUV(uv), 0); }
float4 PSMain(FSOut i) : SV_Target {
    const float REDUCE_MIN = 1.0 / 128.0, REDUCE_MUL = 1.0 / 8.0, SPAN_MAX = 8.0;
    float2 tx = u_Texel.xy;
    float nw = T(i.UV + float2(-1.0, -1.0) * tx).a;
    float ne = T(i.UV + float2( 1.0, -1.0) * tx).a;
    float sw = T(i.UV + float2(-1.0,  1.0) * tx).a;
    float se = T(i.UV + float2( 1.0,  1.0) * tx).a;
    float4 center = T(i.UV);
    float m = center.a;
    float lumaMin = min(m, min(min(nw, ne), min(sw, se)));
    float lumaMax = max(m, max(max(nw, ne), max(sw, se)));
    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125)) return center;
    float2 dir = float2(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * 0.25 * REDUCE_MUL, REDUCE_MIN);
    float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpMin, (float2)(-SPAN_MAX), (float2)SPAN_MAX) * tx;
    float4 a = 0.5 * (T(i.UV + dir * (1.0 / 3.0 - 0.5)) + T(i.UV + dir * (2.0 / 3.0 - 0.5)));
    float4 b = a * 0.5 + 0.25 * (T(i.UV - dir * 0.5) + T(i.UV + dir * 0.5));
    return (b.a < lumaMin || b.a > lumaMax) ? a : b;
}
)";

inline const char* Upscale = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Params; };
Texture2D t0 : register(t0);
float4 T(float2 uv) { return t0.SampleLevel(sLinearClamp, RTUV(uv), 0); }
float4 PSMain(FSOut i) : SV_Target {
    if (u_Params.z < 0.5) return T(i.UV);
    float2 size = u_Params.xy;
    float2 texel = 1.0 / size;
    float2 pos = i.UV * size;
    float2 tc = floor(pos - 0.5) + 0.5;
    float2 f = pos - tc;
    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);
    float2 w12 = w1 + w2;
    float2 off12 = w2 / w12;
    float2 t0c = (tc - 1.0) * texel, t3c = (tc + 2.0) * texel, t12 = (tc + off12) * texel;
    float4 c = (float4)0.0;
    c += T(float2(t0c.x, t0c.y)) * w0.x * w0.y;
    c += T(float2(t12.x, t0c.y)) * w12.x * w0.y;
    c += T(float2(t3c.x, t0c.y)) * w3.x * w0.y;
    c += T(float2(t0c.x, t12.y)) * w0.x * w12.y;
    c += T(float2(t12.x, t12.y)) * w12.x * w12.y;
    c += T(float2(t3c.x, t12.y)) * w3.x * w12.y;
    c += T(float2(t0c.x, t3c.y)) * w0.x * w3.y;
    c += T(float2(t12.x, t3c.y)) * w12.x * w3.y;
    c += T(float2(t3c.x, t3c.y)) * w3.x * w3.y;
    float4 a = T(tc * texel), b = T((tc + float2(1, 0)) * texel);
    float4 d = T((tc + float2(0, 1)) * texel), e = T((tc + float2(1, 1)) * texel);
    return clamp(c, min(min(a, b), min(d, e)), max(max(a, b), max(d, e)));
}
)";

inline const char* Sharpen = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
cbuffer CB0 : register(b0) { float4 u_Params; };
Texture2D t0 : register(t0);
float3 T(float2 uv) { return t0.SampleLevel(sLinearClamp, RTUV(uv), 0).rgb; }
float4 PSMain(FSOut i) : SV_Target {
    float2 tx = u_Params.xy;
    float3 c = T(i.UV);
    float3 n = T(i.UV + float2(0.0, -tx.y));
    float3 s = T(i.UV + float2(0.0,  tx.y));
    float3 e = T(i.UV + float2( tx.x, 0.0));
    float3 w = T(i.UV + float2(-tx.x, 0.0));
    float3 mn = min(c, min(min(n, s), min(e, w)));
    float3 mx = max(c, max(max(n, s), max(e, w)));
    float3 amp = sqrt(saturate(min(mn, 1.0 - mx) / max(mx, (float3)1e-4)));
    float3 wgt = -amp * lerp(0.125, 0.2, u_Params.z);
    float3 result = (c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt);
    return float4(saturate(result), 1.0);
}
)";

// ---------------------------------------------------------------------------
// UI: the font atlas is an image texture (not a render target): no flip.
// ---------------------------------------------------------------------------
inline const char* UI = LAPIS_HLSL_PRELUDE R"(
cbuffer CB0 : register(b0) { float4 u_Screen; };
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
struct VSIn {
    float2 Pos    : ATTRIB0;
    float2 UV     : ATTRIB1;
    float4 Color  : ATTRIB2;
    float4 Rect   : ATTRIB3;
    float4 Params : ATTRIB4;
    float4 Clip   : ATTRIB5;
};
struct VSOut {
    float4 Pos    : SV_Position;
    float2 UV     : TEXCOORD0;
    float4 Color  : TEXCOORD1;
    float4 Rect   : TEXCOORD2;
    float4 Params : TEXCOORD3;
    float4 Clip   : TEXCOORD4;
    float2 Pixel  : TEXCOORD5;
};
VSOut VSMain(VSIn i) {
    VSOut o;
    o.UV = i.UV; o.Color = i.Color; o.Rect = i.Rect; o.Params = i.Params; o.Clip = i.Clip; o.Pixel = i.Pos;
    o.Pos = ClipFix(float4(i.Pos.x / u_Screen.x * 2.0 - 1.0, 1.0 - i.Pos.y / u_Screen.y * 2.0, 0.0, 1.0));
    return o;
}
float RoundedBox(float2 p, float2 halfSize, float r) {
    float2 q = abs(p) - halfSize + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
float4 PSMain(VSOut i) : SV_Target {
    if (i.Pixel.x < i.Clip.x || i.Pixel.y < i.Clip.y || i.Pixel.x >= i.Clip.z || i.Pixel.y >= i.Clip.w) discard;
    float mode = i.Params.y;
    if (mode > 3.5) return t1.Sample(sLinearClamp, i.UV) * i.Color;
    float alpha;
    if (mode < 0.5) {
        float d = t0.Sample(sLinearClamp, i.UV).r;
        float w = max(fwidth(d) * 0.75, 0.0001);
        alpha = smoothstep(0.5 - w * 1.3, 0.5 + w * 0.7, d);
    } else {
        float2 halfSize = i.Rect.zw * 0.5;
        float r = min(i.Params.x, min(halfSize.x, halfSize.y));
        float dist = RoundedBox(i.Rect.xy - halfSize, halfSize, r);
        if (mode < 1.5) alpha = saturate(0.5 - dist);
        else if (mode < 2.5) alpha = saturate(0.5 - dist) * saturate(dist + i.Params.z + 0.5);
        else { float soft = max(i.Params.z, 0.001); alpha = 1.0 - smoothstep(-soft, soft, dist); }
    }
    return float4(i.Color.rgb, i.Color.a * alpha);
}
)";

// D3D12 backend only: copies sample 0 of a multisampled depth buffer into a
// single-sampled depth texture (D3D can't ResolveSubresource depth).
inline const char* DepthResolve = LAPIS_HLSL_PRELUDE LAPIS_HLSL_FULLSCREEN_VS R"(
Texture2DMS<float> t0 : register(t0);
float PSMain(FSOut i) : SV_Depth { return t0.Load(int2(i.Pos.xy), 0); }
)";

#undef LAPIS_HLSL_PRELUDE
#undef LAPIS_HLSL_FULLSCREEN_VS

} // namespace HLSL
