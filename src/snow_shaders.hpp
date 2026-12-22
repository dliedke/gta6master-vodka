#pragma once

// HLSL (Shader Model 5) for src/snow_render.cpp, compiled on first use.
namespace snow {

inline constexpr char kShaderSource[] = R"hlsl(
cbuffer Snow : register(b0) {
    float3 cam;      float time;
    float3 right;    float tan_x;
    float3 up;       float tan_y;
    float3 forward;  float near_plane;
    float2 size;     float ground;      float outdoors;
    float3 drift;    float box;          // wind offset (xy) and distance fallen (z) so far
    float flake_size; float haze;       float brightness;  float seed;
    float first;     float smooth_lum;  float shelter;     float unused;
};
Texture2D<float4> t_albedo : register(t0);   // copy of target 0: colour, material id in alpha
Texture2D<float4> t_normal : register(t1);   // copy of target 1: gloss, octahedral world normal; in the haze: the snow cover
Texture2D<float4> t_ambient : register(t2);  // target 3
Texture2D<float> t_depth : register(t3);     // reversed: 0 is the sky
Texture2D<float4> t_scene : register(t4);    // lit colour
StructuredBuffer<float4> t_light : register(t5);
RWStructuredBuffer<float4> u_light : register(u0);
static const uint GX = 32, GY = 18;

float4 fullscreen_vs(uint id : SV_VertexID) : SV_Position {
    return float4(id == 2 ? 3.0 : -1.0, id == 1 ? 3.0 : -1.0, 0.0, 1.0);
}

float3 decode_normal(float3 c) {
    uint3 b = (uint3)round(c * 255.0);
    uint p = b.x | b.y << 8 | b.z << 16;
    float2 e = float2(p & 0xfff, p >> 12) / 2047.5 - 1.0;
    float3 n = float3(e, 1.0 - abs(e.x) - abs(e.y));
    float t = saturate(-n.z);
    n.x += n.x >= 0 ? -t : t;
    n.y += n.y >= 0 ? -t : t;
    return normalize(n);
}

// The buffers before lighting. Blending mixes the snow over the colour and the reflectance; the
// normal is packed, so that target is written whole from the copy.
float2 oct_wrap(float2 v) { return (1.0 - abs(v.yx)) * float2(v.x >= 0 ? 1 : -1, v.y >= 0 ? 1 : -1); }
float3 encode_normal(float3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    float2 e = n.z >= 0 ? n.xy : oct_wrap(n.xy);
    uint2 q = (uint2)round(saturate(e * 0.5 + 0.5) * 4095.0);
    uint p = q.x | q.y << 12;
    return float3(p & 0xff, p >> 8 & 0xff, p >> 16) / 255.0;
}
float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float4 h = frac(sin(float4(dot(i, float2(12.9898, 78.233)), dot(i + float2(1, 0), float2(12.9898, 78.233)),
        dot(i + float2(0, 1), float2(12.9898, 78.233)), dot(i + 1.0, float2(12.9898, 78.233)))) * 43758.5453);
    return lerp(lerp(h.x, h.y, f.x), lerp(h.z, h.w, f.x), f.y);
}
// Height of the wind-blown layer, 0 to 1.
float drifts(float2 p) { return noise(p * float2(0.45, 0.8)) * 0.62 + noise(p * 1.9 + 7.3) * 0.28 + noise(p * 5.3) * 0.10; }
// 1 when something visible hangs above the point: a porch, a gas station, a tree crown.
float roofed(float3 world, float2 pixel) {
    float jitter = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
    float hits = 0;
    [loop] for (uint k = 0; k < 20; ++k) {
        float3 rel = world + float3(0, 0, 2.0 + (k + jitter) * 0.33) - cam;
        float z = dot(rel, forward);
        if (z < 0.3) break;
        float2 at = float2(dot(rel, right) / (z * tan_x), dot(rel, up) / (z * tan_y));
        if (any(abs(at) >= 1)) break;
        int3 texel = int3((at * float2(0.5, -0.5) + 0.5) * size, 0);
        float behind = z - near_plane / max(t_depth.Load(texel), 1e-7);
        if (behind < 0.05 + z * 0.004 || behind > 3.5) continue;
        // Snow finds its way through leaves.
        hits += (uint)round(t_albedo.Load(texel).a * 255.0) == 5 ? 0.12 : 1.0;
    }
    return smoothstep(0.0, 3.0, hits);
}
bool person(uint material) { return material == 6 || material == 7 || material == 29; }
// 1 on a thing somebody holds or wears: a gun in the hand, a bag on the back.
float carried(float2 pixel, float z) {
    float reach = 0.42 / (z * tan_y) * size.y * 0.5;
    float hits = 0;
    [loop] for (uint k = 0; k < 24; ++k) {
        float2 offset = float2(cos(k * 2.399963), sin(k * 2.399963)) * sqrt((k + 0.5) / 24.0) * reach;
        int3 other = int3(clamp(pixel + offset, 0, size - 1), 0);
        if (abs(near_plane / max(t_depth.Load(other), 1e-7) - z) > 0.45) continue;
        hits += person((uint)round(t_albedo.Load(other).a * 255.0));
    }
    return saturate(hits * 0.5 - 0.5);
}
float3 world_at(float2 pixel, float z) {
    float2 screen = pixel / size * float2(2, -2) + float2(-1, 1);
    return cam + (forward + right * screen.x * tan_x + up * screen.y * tan_y) * z;
}
// How the surface itself lies, from the depth: the grains of asphalt exist only in its normals.
float3 lie(float2 pixel, float3 world, float z) {
    float apart = clamp(round(0.05 / (z * tan_y) * size.y * 0.5), 1.0, 12.0);
    float3 along[2];
    [unroll] for (uint k = 0; k < 2; ++k) {
        float2 offset = k ? float2(0, apart) : float2(apart, 0);
        float2 a = clamp(pixel + offset, 0.5, size - 0.5), b = clamp(pixel - offset, 0.5, size - 0.5);
        float za = near_plane / max(t_depth.Load(int3(a, 0)), 1e-7), zb = near_plane / max(t_depth.Load(int3(b, 0)), 1e-7);
        // The side that is on the same surface.
        bool first_side = all(a == pixel + offset) && (abs(za - z) < abs(zb - z) || any(b != pixel - offset));
        along[k] = first_side ? world_at(a, za) - world : world - world_at(b, zb);
    }
    float3 g = cross(along[0], along[1]);
    g /= max(length(g), 1e-12);
    return dot(g, cam - world) < 0 ? -g : g;
}
struct GroundOut {
    float4 albedo : SV_Target0;
    float4 gloss : SV_Target1;
    float4 specular : SV_Target2;
    float cover : SV_Target3;
};
GroundOut ground_ps(float4 pos : SV_Position) {
    int3 at = int3(pos.xy, 0);
    float depth = t_depth.Load(at);
    if (depth <= 0) discard;
    float4 albedo = t_albedo.Load(at);
    // Skin, hair and clothes stay clean: people move, and snow would sit on them like paint.
    uint material = (uint)round(albedo.a * 255.0);
    if (person(material)) discard;
    float4 packed = t_normal.Load(at);
    float3 own = decode_normal(packed.yzw);
    float lum = dot(albedo.rgb, float3(0.3, 0.6, 0.1));
    float z = near_plane / depth;
    float3 world = world_at(pos.xy, z);
    float2 place = world.xy;
    // The slope of the surface without its grass blades and pebbles: snow fills those.
    float reach = clamp(0.22 / (z * tan_y) * size.y * 0.5, 1.5, 40.0);
    float3 sum = own;
    float count = 1;
    [loop] for (uint k = 0; k < 12; ++k) {
        float2 offset = float2(cos(k * 2.399963), sin(k * 2.399963)) * sqrt((k + 0.5) / 12.0) * reach;
        int3 other = int3(clamp(pos.xy + offset, 0, size - 1), 0);
        float other_z = near_plane / max(t_depth.Load(other), 1e-7);
        if (abs(other_z - z) > 0.15 + z * 0.03) continue;
        float3 other_n = decode_normal(t_normal.Load(other).yzw);
        if (material != 5 && dot(other_n, own) < 0.5) continue;  // around a corner; 5 is grass and leaves
        sum += other_n;
        count += 1;
    }
    float even = smoothstep(0.62, 0.86, length(sum) / count);  // low in a tree crown
    float3 n = normalize(lerp(own, normalize(sum), even * 0.9));
    // Streets, floors and flat roofs. Grass blades and leaves (5) have no such surface.
    float3 bed = lie(pos.xy, world, z);
    float flat = material == 5 ? 0.0 : smoothstep(0.84, 0.95, bed.z);
    n = normalize(lerp(n, bed, flat));
    float near = saturate(1.0 - z / 90.0);
    float h = lerp(0.5, drifts(place), near);
    float cover = smoothstep(0.55 - 0.45 * ground, 0.95 - 0.55 * ground, n.z + (lum - 0.2) * 0.1 + (h - 0.5) * 0.35);
    cover *= saturate(ground * 2.0) * outdoors;
    if (cover < 0.004) discard;
    cover *= 1.0 - 0.93 * roofed(world, pos.xy);
    if (material == 0 && t_ambient.Load(at).a < 0.5) cover *= 1.0 - carried(pos.xy, z);
    if (cover < 0.004) discard;
    GroundOut o;
    // Real snow reflects about 90 %, which in the game's sun is a blank white. Keep a trace of the
    // surface so shapes stay readable.
    float3 snow = float3(0.66, 0.69, 0.74) * (0.93 + 0.07 * saturate(lum * 3.0)) * (0.92 + 0.12 * h);
    o.albedo = float4(snow, cover * 0.97);
    // A thick layer hides the small bumps below it, on level ground all of them: a low lamp draws every
    // grain of the asphalt that is left.
    float level = lerp(lerp(0.45, 0.92, smoothstep(0.75, 0.93, n.z)), 1.0, flat);
    float2 slope = float2(drifts(place + float2(0.12, 0)) - h, drifts(place + float2(0, 0.12)) - h) * near;
    float3 smooth_n = normalize(lerp(n, lerp(float3(0, 0, 1), bed, flat), cover * level * ground) + float3(-slope, 0) * 1.6 * cover * ground);
    o.gloss = float4(lerp(packed.x, 0.28, cover), encode_normal(smooth_n));
    o.specular = float4(0.14, 0.14, 0.14, cover);
    o.cover = cover;
    return o;
}

// A 32 x 18 grid of scene brightness, eased over time, that lights the flakes and the haze.
float3 squash(float3 c) { return c / (1.0 + dot(c, 0.3333)); }
float3 unsquash(float3 c) { return c / max(1.0 - dot(c, 0.3333), 0.02); }
[numthreads(8, 6, 1)]
void light_cs(uint3 id : SV_DispatchThreadID) {
    float3 sum = 0;
    [loop] for (uint k = 0; k < 8; ++k) {
        float2 j = frac(float2(k * 0.618034 + 0.21, k * 0.381966 + 0.13));
        sum += squash(clamp(t_scene.Load(int3((id.xy + j) / float2(GX, GY) * size, 0)).rgb, 0, 1000));
    }
    float3 c = unsquash(sum / 8.0);
    uint slot = 1 + id.y * GX + id.x;
    float4 old = u_light[slot];
    u_light[slot] = float4(old.w > 0 ? lerp(old.rgb, c, smooth_lum) : c, 1);
}
// Entry 0: the average of the picture.
[numthreads(1, 1, 1)]
void average_cs() {
    float3 sum = 0;
    [loop] for (uint k = 0; k < 82; ++k) sum += squash(u_light[1 + k * 7].rgb);
    u_light[0] = float4(unsquash(sum / 82.0), 1);
}

float3 light_at(float2 uv) {
    float2 g = clamp(uv * float2(GX, GY) - 0.5, 0, float2(GX - 1.001, GY - 1.001));
    uint2 i = (uint2)g;
    float2 f = g - i;
    float3 a = lerp(t_light[1 + i.y * GX + i.x].rgb, t_light[2 + i.y * GX + i.x].rgb, f.x);
    float3 b = lerp(t_light[1 + (i.y + 1) * GX + i.x].rgb, t_light[2 + (i.y + 1) * GX + i.x].rgb, f.x);
    float3 c = lerp(a, b, f.y);
    return lerp(c, t_light[0].rgb, 0.4);
}
float3 whiten(float3 c) { return lerp(c, dot(c, float3(0.3, 0.6, 0.1)).xxx * float3(0.97, 1.0, 1.05), 0.88); }

// Snow below an orange street lamp would look like sand. The stronger the tint, the more of it goes; sun
// and blue shadows keep theirs. Snow also throws light back into its dark corners.
float3 snow_white(float3 c, float cover) {
    float high = max(c.r, max(c.g, c.b)), low = min(c.r, min(c.g, c.b));
    float lum = dot(c, float3(0.3, 0.6, 0.1));
    float tint = smoothstep(0.2, 0.65, 1.0 - low / max(high, 1e-6));
    c = lerp(c, lum * float3(0.97, 1.0, 1.05), tint * 0.88 * cover);
    float average = dot(t_light[0].rgb, float3(0.3, 0.6, 0.1));
    return c * (1.0 + 0.9 * cover * saturate(1.0 - lum / max(average, 1e-6)));
}
// Falling snow far away reads as a white veil that swallows the distance.
float4 haze_ps(float4 pos : SV_Position) : SV_Target {
    float d = t_depth.Load(int3(pos.xy, 0));
    float dist = d > 0 ? near_plane / d : 4000.0;
    float a = (1.0 - exp(-max(dist - 8.0, 0.0) * haze * 0.0065)) * saturate(haze) * (d > 0 ? 0.85 : 0.6) * outdoors;
    float3 scene = snow_white(t_scene.Load(int3(pos.xy, 0)).rgb, t_normal.Load(int3(pos.xy, 0)).r);
    return float4(lerp(scene, whiten(light_at(pos.xy / size)) * 1.15, a), 1);
}

struct Flake {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float4 color : COLOR0;
    nointerpolation float2 extra : TEXCOORD1;  // view distance, shape seed
};
float hash1(uint n) {
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return (n & 0x7fffffffu) / 2147483648.0;
}
Flake flake_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    static const float2 corners[6] = {{-1, -1}, {1, -1}, {-1, 1}, {-1, 1}, {1, -1}, {1, 1}};
    uint h = iid * 7u + (uint)seed;
    float3 r = float3(hash1(h), hash1(h + 1), hash1(h + 2));
    float r3 = hash1(h + 3), r4 = hash1(h + 4), r5 = hash1(h + 5);
    // Light flakes: slow fall, each with its own speed and a two-part sway.
    float3 moved = float3(drift.xy * (0.7 + 0.6 * r4), -drift.z * (0.65 + 0.7 * r3));
    float phase = r5 * 6.2832;
    float rate = 0.7 + 1.3 * r4;
    moved.xy += float2(sin(time * rate + phase), cos(time * rate * 0.83 + phase * 1.7)) * (0.12 + 0.22 * r3);
    moved.z += sin(time * rate * 1.6 + phase) * 0.06;
    // The volume lies ahead of the camera and wraps, so flakes stay put in the world while it moves.
    float3 ahead = forward * box * 0.34;
    float3 cell = frac(r + (moved - cam - ahead) / box) - 0.5;
    float3 rel = cell * box + ahead;
    float z = dot(rel, forward);
    Flake o;
    o.pos = float4(0, 0, 0, -1);
    o.uv = 0; o.color = 0; o.extra = 0;
    float dist = length(rel);
    float3 inside = saturate((0.5 - abs(cell)) / 0.08);
    float edge = inside.x * inside.y * inside.z * saturate((dist - max(first, shelter)) / (max(first, shelter) * 0.8 + 0.2));
    if (z < 0.2 || edge <= 0) return o;
    float2 centre = float2(dot(rel, right) / (z * tan_x), dot(rel, up) / (z * tan_y));
    if (any(abs(centre) > 1.15)) return o;
    float radius = flake_size * (0.6 + 0.9 * r4 * r4);
    float pixels = radius / (z * tan_y) * size.y * 0.5;
    float drawn = max(pixels, 0.85);
    float alpha = saturate(pixels / drawn * pixels / drawn * 1.6) * edge * outdoors;
    float turn = phase + time * (r3 - 0.5) * 2.0;
    float2 c = corners[vid];
    float2 q = float2(c.x * cos(turn) - c.y * sin(turn), c.x * sin(turn) + c.y * cos(turn));
    o.pos = float4(centre + q * drawn * 2.0 / size, 0, 1);
    o.uv = c;
    float2 uv = saturate(centre * float2(0.5, -0.5) + 0.5);
    o.color = float4(whiten(light_at(uv)) * brightness * (0.85 + 0.3 * r5), alpha);
    o.extra = float2(z, r3 * 6.2832);
    return o;
}
float4 flake_ps(Flake i) : SV_Target {
    // The picture may be larger than the depth: the upscaler comes in between.
    float2 texels;
    t_depth.GetDimensions(texels.x, texels.y);
    float d = t_depth.Load(int3(i.pos.xy / size * texels, 0));
    float scene = d > 0 ? near_plane / d : 1e6;
    float visible = saturate((scene - i.extra.x) * 4.0 + 0.5);
    float r = length(i.uv);
    float a = atan2(i.uv.y, i.uv.x) + i.extra.y;
    // Slightly ragged clumps, soft at the rim.
    float rim = 0.88 + 0.05 * sin(a * 5.0) + 0.05 * sin(a * 7.0 + i.extra.y * 3.0);
    float shape = smoothstep(0.0, 0.55, rim - r);
    float alpha = i.color.a * shape * visible;
    if (alpha < 0.003) discard;
    return float4(i.color.rgb, alpha);
}
)hlsl";

} // namespace snow
