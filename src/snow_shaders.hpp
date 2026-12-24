#pragma once

// HLSL (Shader Model 5) for src/snow_render.cpp, compiled on first use.
namespace snow {

// In parts, because VS 2022 (the CI) takes at most 16380 bytes in one literal.
inline constexpr char kShaderSource[] = R"hlsl(
cbuffer Snow : register(b0) {
    float3 cam;      float time;
    float3 right;    float tan_x;
    float3 up;       float tan_y;
    float3 forward;  float near_plane;
    float2 size;     float ground;      float outdoors;
    float3 drift;    float box;          // wind offset (xy) and distance fallen (z) so far
    float flake_size; float haze;       float brightness;  float seed;
    float first;     float smooth_lum;  float shelter;     float map_on;
    float2 map;      float map_width;    float unused;     // the track map: its centre and metres across
};
Texture2D<float4> t_albedo : register(t0);   // copy of target 0: colour, material id in alpha
Texture2D<float4> t_normal : register(t1);   // copy of target 1: gloss, octahedral world normal; in the haze: the snow cover
Texture2D<float4> t_ambient : register(t2);  // target 3
Texture2D<float> t_depth : register(t3);     // reversed: 0 is the sky
Texture2D<float4> t_scene : register(t4);    // lit colour
StructuredBuffer<float4> t_light : register(t5);
Texture2D<float4> t_tracks : register(t6);   // the ground from above: pressed down, raised rim, height
SamplerState s_linear : register(s0);        // nothing outside the picture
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
// Where the wind left more snow, 0 to 1.
float mounds(float2 p) {
    float2 q = float2(p.x * 0.8 + p.y * 0.6, p.y * 0.8 - p.x * 0.6);
    float sum = 0;
    [loop] for (uint k = 0; k < 3; ++k)
        sum += noise(k == 0 ? q * float2(0.38, 0.55) : k == 1 ? p * 1.15 + 3.7 : q * 2.9 + 9.1) * (k == 0 ? 0.62 : k == 1 ? 0.29 : 0.09);
    return sum;
}
// 0 to 1, different on neighbouring pixels: samples in a fixed pattern would draw copies of what they hit.
float scatter(float2 pixel) { return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))); }
// 1 when something visible hangs above the point: a porch, a gas station, a tree crown.
float roofed(float3 world, float2 pixel) {
    float jitter = scatter(pixel);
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
        hits += (uint)round(t_albedo.Load(texel).a * 255.0) == 5 ? 0.05 : 1.0;
    }
    return smoothstep(1.0, 5.0, hits);
}
float3 world_at(float2 pixel, float z) {
    float2 screen = pixel / size * float2(2, -2) + float2(-1, 1);
    return cam + (forward + right * screen.x * tan_x + up * screen.y * tan_y) * z;
}
// How the surface itself lies, from the depth: the grains of asphalt exist only in its normals.
float3 lie(float2 pixel, float3 world, float z, float step) {
    float apart = clamp(round(step / (z * tan_y) * size.y * 0.5), 1.0, step * 240.0);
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
uint material_at(int3 texel) { return (uint)round(t_albedo.Load(texel).a * 255.0); }
static const uint CLOTH = 7;  // clothes, but also cushions, awnings and the soft top of a car
bool person(uint material) { return material == 6 || material == CLOTH || material == 29; }
// Moss and weeds painted on a street: everything around lies in the same plane, and part of it is street.
bool painted(float2 pixel, float3 world, float3 n, float z) {
    float reach = 0.5 / (z * tan_y) * size.y * 0.5;
    uint street = 0;
    [loop] for (uint k = 0; k < 10; ++k) {
        float2 at = clamp(floor(pixel + float2(cos(k * 2.399963), sin(k * 2.399963)) * sqrt((k + 1) / 10.0) * reach) + 0.5, 0.5, size - 0.5);
        float3 seen = world_at(at, near_plane / max(t_depth.Load(int3(at, 0)), 1e-7));
        if (abs(dot(seen - world, n)) > 0.01 + z * 0.001) return false;
        if (material_at(int3(at, 0)) != 5) ++street;
    }
    return street >= 3;
}
// How much of what is seen 0.2 to 0.4 m around the point lies in its plane, 0 to 1: high on a floor, a
// table or a cushion, low on a body or a thing somebody carries. Something else in front of the plane
// hides it and does not count.
float wide(float2 pixel, float3 world, float3 n, float z, uint material, float slack) {
    float3 side = normalize(cross(n, abs(n.z) < 0.9 ? float3(0, 0, 1) : float3(0, 1, 0)));
    float3 across = cross(n, side);
    float hits = 0, seen = 0, turn = scatter(pixel) * 6.2832;
    slack += z * 0.001;
    [loop] for (uint k = 0; k < 16; ++k) {
        float3 rel = world - cam + (side * cos(k * 2.399963 + turn) + across * sin(k * 2.399963 + turn)) * (0.2 + 0.0125 * k);
        float there = dot(rel, forward);
        if (there < 0.1) continue;
        float2 at = float2(dot(rel, right) / (there * tan_x), dot(rel, up) / (there * tan_y));
        if (any(abs(at) >= 1)) continue;
        int3 texel = int3((at * float2(0.5, -0.5) + 0.5) * size, 0);
        float behind = near_plane / max(t_depth.Load(texel), 1e-7) - there;
        float off = abs(behind / there * dot(rel, n));
        uint other = material_at(texel);
        if (behind < 0 && off > slack && !(material == CLOTH && other == CLOTH)) continue;
        seen += 1;
        if (off < slack && abs(behind) < 0.3 + there * 0.05 && (material == CLOTH ? other == CLOTH : !person(other))) hits += 1;
    }
    return hits / max(seen, 8.0);
}
// 1 on a thing somebody holds or wears: a gun in the hand, a bag on the back. Cloth that faces up is
// more likely a cushion than clothes.
float carried(float2 pixel, float z) {
    float reach = 0.42 / (z * tan_y) * size.y * 0.5;
    float hits = 0;
    [loop] for (uint k = 0; k < 24; ++k) {
        float2 offset = float2(cos(k * 2.399963), sin(k * 2.399963)) * sqrt((k + 0.5) / 24.0) * reach;
        int3 other = int3(clamp(pixel + offset, 0, size - 1), 0);
        if (abs(near_plane / max(t_depth.Load(other), 1e-7) - z) > 0.45) continue;
        uint material = material_at(other);
        if (person(material)) hits += material == CLOTH && decode_normal(t_normal.Load(other).yzw).z > 0.75 ? -1 : 1;
    }
    return saturate(hits * 0.5 - 0.5);
}
struct GroundOut {
    float4 albedo : SV_Target0;
    float4 gloss : SV_Target1;
    float4 specular : SV_Target2;
    float cover : SV_Target3;
};
static const float THIN = 0.05, MOUND = 0.13;  // metres: the least snow on level ground, and the mounds on it
static const float PACKED = 0.012;              // what a foot or a wheel leaves of a thin layer
static const float SINKS = 0.04;               // how deep they go into a thick one: deeper prints look like holes
static const float BURIES = 0.28;               // no layer reaches higher
static const float MAP_HEIGHT = 64.0;           // metres in the height of the track map
// How far feet and wheels pressed the snow down at a place, and how much of the rim around that lies there.
float2 trodden(float2 p, float floor_z) {
    float2 uv = (p - map) / map_width;
    float inside = saturate((0.5 - max(abs(uv.x), abs(uv.y))) * 12.0);
    if (map_on <= 0 || inside <= 0) return 0;
    float3 found = t_tracks.SampleLevel(s_linear, uv * float2(1, -1) + 0.5, 0).xyz;
    // Not the marks on the bridge above.
    return found.xy * (inside * smoothstep(0.9, 0.6, abs((found.z - 0.5) * MAP_HEIGHT + cam.z - floor_z)));
}
)hlsl"
R"hlsl(// Height of the snow in metres. `along` spreads the marks over a pixel that covers much ground.
float layer(float2 p, float amount, float floor_z, float2 along, out float pressed) {
    float2 mark = 0;
    uint taps = any(along != 0) ? 4 : 1;
    [loop] for (uint k = 0; k < taps; ++k) mark += trodden(p + along * (taps > 1 ? k * 0.25 - 0.375 : 0.0), floor_z) / taps;
    pressed = mark.x;
    float whole = amount * (THIN + MOUND * mounds(p));
    return lerp(whole, max(whole - SINKS, min(whole, PACKED)), mark.x) + mark.y * (1.0 - mark.x) * 0.010 * amount;
}
// How far a point is above the ground that shows right below it: the face of a curb, a wheel, a pole, a
// foot. 1000 when there is no such ground. `rise` is what the line of sight back to the camera gains over
// that ground with each metre.
float lifted(float2 start, float3 world, float3 back, out float rise) {
    float flat_way = max(length(back.xy), 1e-3), reach = 0.4 + 0.6 * flat_way / max(back.z, 0.02);
    float2 first_tap = 0, last = 0;  // how far towards the camera, and the height there
    rise = back.z;
    // Down the picture, to what lies half a metre below the point, or to the edge of the picture.
    float3 low = world - float3(0, 0, 0.52) - cam;
    float there = dot(low, forward);
    if (there < 0.1) return 1000.0;
    float2 end = (float2(dot(low, right) / (there * tan_x), dot(low, up) / (there * tan_y)) * float2(0.5, -0.5) + 0.5) * size;
    float2 way = end - start;
    if (way.y < 3) return 1000.0;
    way *= saturate((size.y - 1.0 - start.y) / way.y);
    [loop] for (uint k = 0, found = 0; k < 5; ++k) {
        float2 pixel = floor(start + way * (0.4 + 0.15 * k)) + 0.5;
        if (pixel.x < 0 || pixel.x > size.x) break;
        float3 seen = world_at(pixel, near_plane / max(t_depth.Load(int3(pixel, 0)), 1e-7));
        float2 tap = float2(dot(seen.xy - world.xy, back.xy) / flat_way, seen.z);
        if (tap.y < world.z - 2.0 * BURIES || tap.y > world.z + BURIES || length(seen.xy - world.xy) > reach) break;
        uint other = material_at(int3(pixel, 0));
        if (person(other) || other == 16) { found = 0; continue; }
        // Three on one line are the ground, which may slope.
        if (++found >= 3) {
            float2 on = last - first_tap;
            float grade = on.x > 0.01 ? on.y / on.x : 0.0;
            float lift = world.z - (first_tap.y - grade * first_tap.x);
            if (abs(on.y) < 0.35 * max(on.x, 0.0) + 0.002 && abs(last.y + grade * (tap.x - last.x) - tap.y) < 0.003 + 0.1 * abs(tap.x - last.x)
                && lift < BURIES && lift > -0.05) {
                rise = back.z - grade * flat_way;
                return max(lift, 0.0);
            }
        }
        first_tap = last;
        last = tap;
    }
    return 1000.0;
}
// Follows the line of sight back from a point to where it goes into the snow, which stands above what the
// game drew. `rise` is what the line gains over the ground with each metre.
bool buried(float3 world, float3 back, float lift, float rise, float amount, out float2 place) {
    place = world.xy;
    float top = amount * (THIN + MOUND) + 0.025, floor_z = world.z - lift, unused_mark;
    if (lift >= top) return false;
    float t = min((top - lift) / max(rise, 0.02), 4.0);
    float step = t / 10.0, before = 1;
    [loop] for (uint k = 0; k < 11 && before > 0; ++k) {
        if (k > 0) t -= step;
        float gap = lift + rise * t - layer(world.xy + back.xy * t, amount, floor_z, 0, unused_mark);
        if (k > 0 && gap <= 0) t += step * gap / (gap - before);
        before = gap;
    }
    if (before > 0) return false;
    place = world.xy + back.xy * max(t, 0.0);
    return true;
}
GroundOut ground_ps(float4 pos : SV_Position) {
    int3 at = int3(pos.xy, 0);
    float depth = t_depth.Load(at);
    if (depth <= 0) discard;
    float4 albedo = t_albedo.Load(at);
    uint material = (uint)round(albedo.a * 255.0);
    float z = near_plane / depth;
    float3 world = world_at(pos.xy, z);
    float3 back = normalize(cam - world);
    // Skin and hair stay clean: people move, and snow would sit on them like paint. Only the snow they
    // stand or lie in covers them.
    bool body = person(material) && material != CLOTH;
    bool thing = person(material) || t_ambient.Load(at).a < 0.5;  // not terrain, streets, houses or plants
    float3 bed = lie(pos.xy, world, z, 0.05);
    float3 broad = lie(pos.xy, world, z, 0.15);
    float flat = smoothstep(0.84, 0.95, bed.z);
    // Grass blades and leaves (5) are no such surface, but moss and weeds painted on a street are.
    if (material == 5 && flat > 0) flat = z < 25.0 && painted(pos.xy, world, bed, z) ? flat : 0.0;
    // A gun in the hand and shoes are not ground, whichever way they face.
    float held = material == 0 && thing ? carried(pos.xy, z) : 0.0;
    bool level_ground = flat > 0.5 && material != 16 && !person(material) && held <= 0;
    float lift = 1000.0, rise = 0;
    if (material != 5 && z < 60.0 && !level_ground) lift = lifted(pos.xy, world, back, rise);
    if (body && lift > BURIES) discard;
    float whole = saturate(ground * 2.0) * outdoors * (1.0 - 0.93 * roofed(world, pos.xy));
    if (whole < 0.004) discard;

    float4 packed = t_normal.Load(at);
    float3 own = decode_normal(packed.yzw);
    float lum = dot(albedo.rgb, float3(0.3, 0.6, 0.1));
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
    // Streets, floors and flat roofs.
    n = normalize(lerp(n, bed, flat));

    // The layer has a height: what is seen is where the line of sight goes into it.
    float near = saturate(1.0 - z / 90.0);
    float thick = ground * whole * saturate(near * 2.0);
    // Every function is copied to where it is called, and the driver needs seconds for a long shader: so
    // the expensive ones have one call each, in a loop where it takes more.
    bool sunk = false;
    float2 place = world.xy;
    float stands = level_ground ? 0.0 : lift, floor_z = world.z;
    if (stands < BURIES) {
        sunk = buried(world, back, stands, max(level_ground ? dot(back, bed) / bed.z : rise, 0.0), thick, place);
        floor_z -= stands;
    }

    float h = lerp(0.5, mounds(place), near);
    float cover = 0;
    if (!body) {
        cover = whole * smoothstep(0.55 - 0.45 * ground, 0.95 - 0.55 * ground, n.z + (lum - 0.2) * 0.1 + (h - 0.5) * 0.35);
        bool cloth = material == CLOTH;
        float open = cloth || (held > 0 && lift >= BURIES) ? wide(pos.xy, world, broad, z, material, cloth ? 0.03 : 0.05) : 0.0;
        if (cloth) cover *= smoothstep(0.5, 0.75, broad.z) * smoothstep(0.3, 0.6, open);
        // The ground next to a person is not carried. What stands on it there is a shoe.
        else if (held > 0) cover *= 1.0 - held * (1.0 - smoothstep(0.4, 0.7, open));
    }
    float pressed = 0;
    float2 slope = 0;
    if (sunk) {
        // One pixel far away is a long strip of ground.
        float strip = z * tan_y * 2.0 / size.y / max(back.z, 0.05);
        float2 along = strip > 0.03 ? back.xy / max(length(back.xy), 1e-4) * min(strip, 1.5) : 0;
        float apart = clamp(strip * 0.7, 0.035, 0.5);
        float3 heights = 0;  // to the east, to the north and here
        [loop] for (uint k = 0; k < 3; ++k) {
            float height = layer(place + float2(k == 0, k == 1) * apart, thick, floor_z, along, pressed);
            heights += height * float3(k == 0, k == 1, k == 2);
        }
        slope = (heights.xy - heights.z) / apart * 1.4;
        if (!level_ground) {
            cover = max(cover, whole * smoothstep(0.0, 0.25, ground));
            n = float3(0, 0, 1);
        }
    } else {
        float3 heights = 0, marks = 0;
        // Trodden grass: the blades hide how deep the print is.
        bool grass = material == 5 && map_on > 0;
        [loop] for (uint k = 0; k < 3; ++k) {
            float3 which = float3(k == 0, k == 1, k == 2);
            if (k < 2) heights += (mounds(place + which.xy * 0.12) - h) * which;
            if (!grass) continue;
            float2 mark = trodden(place + which.xy * 0.04, floor_z);
            marks += dot(mark, float2(-1, 0.2)) * which;
            if (k == 2) pressed = mark.x * 0.8;
        }
        slope = heights.xy * near * 1.2 + (marks.xy - marks.z) * 0.5;
        if (lift < BURIES && !person(material) && held <= 0) {
            // Snow leans against what stands in it.
            float bank = thick * (THIN + MOUND * h) + (thing ? 0.03 : 0.09) * thick;
            float leans = smoothstep(bank, bank * 0.6, lift);
            cover = max(cover, whole * leans);
            n = normalize(n + float3(0, 0, leans * 1.5));
        }
    }
    if (cover < 0.004) discard;
    GroundOut o;
    // Real snow reflects about 90 %, which in the game's sun is a blank white. A thin layer keeps a trace
    // of the surface, so shapes stay readable; the bottom of a print is packed and lies in its own shade.
    float3 snow = float3(0.66, 0.69, 0.74) * (sunk ? 1.0 : 0.93 + 0.07 * saturate(lum * 3.0)) * (0.90 + 0.17 * h);
    snow *= lerp(1.0, float3(0.85, 0.88, 0.92), pressed);
    o.albedo = float4(snow, cover * 0.97);
    // A thick layer hides the small bumps below it, on level ground all of them: a low lamp draws every
    // grain of the asphalt that is left.
    float level = sunk ? 1.0 : lerp(lerp(0.45, 0.92, smoothstep(0.75, 0.93, n.z)), 1.0, flat);
    float3 rest = sunk && !level_ground ? n : lerp(float3(0, 0, 1), bed, flat);
    float3 smooth_n = normalize(lerp(n, rest, cover * level * ground) - float3(slope, 0) * cover * ground);
    o.gloss = float4(lerp(packed.x, 0.28, cover), encode_normal(smooth_n));
    o.specular = float4(0.14, 0.14, 0.14, cover);
    o.cover = cover * (1.0 - 0.3 * pressed);
    return o;
}

)hlsl"
R"hlsl(// The track map: every mark is a strip seen from above, a little larger than the mark for its rim. Where
// marks overlap, the deepest counts.
struct MarkOut {
    float4 pos : SV_Position;
    float2 at : TEXCOORD0;                        // metres along the strip, and to its side
    nointerpolation float4 shape : TEXCOORD1;     // length, half width, strength, kind
    float height : TEXCOORD2;
    nointerpolation float along : TEXCOORD3;
};
MarkOut mark_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    static const float2 corners[6] = {{0, -1}, {1, -1}, {0, 1}, {0, 1}, {1, -1}, {1, 1}};
    float4 a = t_light[iid * 3], b = t_light[iid * 3 + 1], c = t_light[iid * 3 + 2];
    float len = length(b.xy - a.xy), margin = a.w + 0.14;
    float2 way = len > 1e-4 ? (b.xy - a.xy) / len : float2(0, 1);
    float2 corner = corners[vid];
    float along = corner.x > 0 ? len + margin : -margin;
    float2 p = a.xy - map + way * along + float2(-way.y, way.x) * corner.y * margin;
    MarkOut o;
    o.pos = float4(p / map_width * 2.0, 0, 1);
    o.at = float2(along, corner.y * margin);
    o.shape = float4(len, a.w, b.w, c.x);
    o.height = lerp(a.z, b.z, saturate(corner.x));
    o.along = c.y;
    return o;
}
float4 mark_ps(MarkOut i) : SV_Target {
    float len = i.shape.x, width = i.shape.y, side = abs(i.at.y);
    float t = i.at.x / max(len, 1e-4);
    bool foot = i.shape.w < 0.5;
    // A narrow heel, a waist and a wide ball.
    if (foot) width *= lerp(0.74, 1.0, smoothstep(0.3, 0.7, t)) - 0.12 * smoothstep(0.25, 0.0, abs(t - 0.38));
    float off = length(float2(side, max(max(-i.at.x, i.at.x - len), 0.0))) - width;
    float press = smoothstep(0.03, -0.03, off);
    float rim = smoothstep(-0.01, 0.03, off) * smoothstep(0.12, 0.04, off);
    // The tread: slanted blocks and a groove in the middle.
    if (!foot) {
        float blocks = abs(frac((i.along + i.at.x + side * 0.8) / 0.10) - 0.5) * 2.0;
        press *= 1.0 - 0.22 * smoothstep(0.55, 0.85, blocks) - 0.15 * smoothstep(0.02, 0.0, side);
    }
    return float4(press * i.shape.z, rim * i.shape.z, saturate((i.height - cam.z) / MAP_HEIGHT + 0.5), 1);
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
