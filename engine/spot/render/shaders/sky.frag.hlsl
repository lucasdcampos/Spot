#include "sky.hlsl"
#include "clouds.hlsl"

// render/cloud_noise.h tells what each channel holds: the noise of the thin layers of clouds high in the sky.
Texture2D<float4> layerNoise : register(t2, space2);
SamplerState layerSampler : register(s2, space2);

struct Input {
    float4 position : SV_Position;
    float4 direction : TEXCOORD0;
};

// The sun's disc gives off the sunlight that crossed the air spread over its solid angle, so it is as bright as the
// real one for its size, far brighter than the sky: in HDR it shows as a small, sharp disc, and the tonemapper's bloom
// spreads it into a halo as a lens does. Its brightness is capped at this many times the sunlight it lets through,
// which a disc of the real sun's size would exceed, so half floats and the bloom stay within range.
static const float SunDiscMaxBrightness = 4000.0;
// The disc is darker and redder toward its edge, where the light comes from higher, cooler layers of the sun (limb
// darkening, per channel, as I(mu) = 1 - u (1 - mu)).
static const float3 SunLimbDarkening = float3(0.5, 0.6, 0.75);
// Without bloom, into a target that is not HDR, the sun spills over what is around it in a glow of its own, about
// this wide in radians, and a fainter halo far beyond.
static const float GlowRadius = 0.0436;
static const float GlowBrightness = 10.0;
static const float HaloBrightness = 0.5;
// How far below the horizon, as the cosine of the angle from level, the ground fades in from the haze.
static const float HorizonFade = 0.08;

// The light from the direction, as the sky lights the scene with it, and as GetSkyLighting() says on the CPU. There is
// no sun, which the scene's directional light already is, nor fog, which surfaces get on their own. Clouds moving
// every frame are left out, but as they cover the sky, the light from above turns to the gray of their bases.
float3 GetCapturedLight(float3 direction, float3 toSun) {
    float3 transmittance;
    const float3 level = float3(direction.x, 0.0, direction.z);
    const float3 horizon = dot(level, level) > 1e-8 ? normalize(level) : float3(1.0, 0.0, 0.0);
    const float3 air = GetSkyLight(direction.y >= 0.0 ? direction : horizon, toSun, transmittance);
    float3 light = lerp(air, overcast.rgb, overcast.a * smoothstep(-0.1, 0.15, direction.y));
    if (direction.y < 0.0) {
        light = lerp(light, groundColor.rgb * groundLight.rgb, 1.0 - exp(direction.y / HorizonFade));
    }
    return light * capture.y;
}

// The thin layers of clouds: how much light they take where they are thickest, seen straight up.
static const float CirrusDepth = 0.36;
static const float AltocumulusDepth = 4.0;
// How much faster than the low clouds the wind carries them, as winds strengthen with height.
static const float AltocumulusWind = 1.15;
static const float CirrusWind = 1.4;
// About how wide, in meters, a puff of altocumulus is.
static const float PuffSize = 650.0;

// The distance from the camera, under the layer at the altitude, along the ray to where it meets it; negative when it
// does not, as for a camera above it.
float GetThinLayerDistance(float altitude, float mu) {
    const float height = view.y;
    if (height >= altitude) {
        return -1.0;
    }
    const float b = (PlanetRadiusMeters + height) * mu;
    const float c = (height - altitude) * (2.0 * PlanetRadiusMeters + height + altitude);
    return -c / (b + sqrt(max(b * b - c, 0.0)));
}

// Where a point of a thin layer is, in meters along the wind and across it.
float2 ToWindFrame(float2 position) {
    const float2 wind = layers.zw;
    return float2(dot(position, wind), dot(position, float2(-wind.y, wind.x)));
}

// What the noise holds at a point of a thin layer, found by its position along the wind and across it in meters, read
// stretched: its texture spans the tile's meters along the wind and across it, so a tile much longer than wide draws
// streaks; dx and dy are how the position moves a pixel over and down, which the noise is filtered by.
float4 SampleLayer(float2 position, float2 dx, float2 dy, float2 tile, float2 offset) {
    const float2 scale = 1.0 / tile;
    return layerNoise.SampleGrad(layerSampler, position * scale + offset, dx * scale, dy * scale);
}

// The same at a mip level, which leaves only the noise's coarsest octaves where it is high.
float4 SampleLayerLevel(float2 position, float2 tile, float2 offset, float level) {
    return layerNoise.SampleLevel(layerSampler, position / tile + offset, level);
}

// A thin layer seen through the air in front of it: the light it scatters toward the viewer, its opacity in w, both
// before the exposure. Most of the sky's blue comes from the air below it, which stays in front of it, and its light
// crosses that air, which dims and reddens it toward the horizon.
float4 SeeThinLayer(float3 cloudLight, float opticalDepth, float altitude, float3 transmittance) {
    const float opacity = 1.0 - exp(-opticalDepth);
    const float below = 1.0 - exp(-altitude * 0.001 / RayleighHeight);
    return float4(cloudLight * pow(max(transmittance, 1e-4), below) * opacity, opacity);
}

// Streaks of ice, high up, drawn out along the wind and bent by its eddies, in patches that come and go; where they
// spread they join into a faint veil. Fibers of every length and width pile up, the long wide ones softly, the short
// thin ones as fine hairs, and thin out toward their ends. Ice scatters light forward more than water does, so they
// glow around the sun.
float4 GetCirrus(float3 direction, float3 toLight, float3 transmittance) {
    const float altitude = layerPlacement.y;
    const float distance = GetThinLayerDistance(altitude, direction.y);
    const float2 position = ToWindFrame(view.xz + direction.xz * max(distance, 0.0) - cloudMotion.xy * CirrusWind);
    const float2 dx = ddx(position);
    const float2 dy = ddy(position);
    const float coverage = layers.y;
    if (coverage <= 0.0 || distance <= 0.0) {
        return 0.0;
    }
    // Patches with ragged edges: broad ones, broken up by smaller ones.
    const float broad = SampleLayer(position, dx, dy, float2(120000.0, 90000.0), 0.5).a;
    const float small = SampleLayer(position, dx, dy, float2(36000.0, 26000.0), 0.2).r;
    const float presence = smoothstep(0.85 - coverage * 1.1, 1.25 - coverage * 1.1, 0.65 * broad + 0.35 * small);
    if (presence <= 0.0) {
        return 0.0;
    }
    // The wind's eddies bend the streaks, slowly from place to place, across the wind and a little along it.
    const float2 eddy =
        float2(SampleLayerLevel(position, float2(80000.0, 80000.0), 0.11, 2.5).r,
               SampleLayerLevel(position, float2(80000.0, 80000.0), 0.63, 2.5).r) -
        0.5;
    const float2 bent = position + eddy * float2(2500.0, 3500.0);
    // Fibers of three lengths, each stretched about twelve times, summed so the finest ride on the coarsest.
    const float coarse = SampleLayer(bent, dx, dy, float2(84000.0, 7000.0), 0.31).b;
    const float middle = SampleLayer(bent, dx, dy, float2(40000.0, 3400.0), 0.62).b;
    const float fine = SampleLayer(bent, dx, dy, float2(19000.0, 1500.0), 0.13).b;
    const float fibers = 0.45 * coarse + 0.3 * middle + 0.25 * fine;
    const float strands = smoothstep(0.36, 0.95, fibers);
    // Bundles of them, longer than wide, come and go, so some streaks are bright and many are faint.
    const float bundles = smoothstep(0.25, 0.85, SampleLayer(bent, dx, dy, float2(64000.0, 16000.0), 0.47).r);
    // Streaks fade toward both ends, and thicken and thin along their length, as the patches around them do.
    const float tapering = smoothstep(0.0, 0.7, small);
    const float veilNoise = SampleLayerLevel(position, float2(70000.0, 70000.0), 0.4, 3.0).r;
    const float veil = smoothstep(0.45, 1.0, veilNoise) * coverage * coverage;
    const float layerCos = abs((PlanetRadiusMeters + view.y) * direction.y + distance) /
                           (PlanetRadiusMeters + altitude);
    const float depth =
        CirrusDepth * presence * (strands * lerp(0.12, 1.0, bundles) * lerp(0.35, 1.0, tapering) + 0.2 * veil) /
        max(layerCos, 0.25);
    const float cosAngle = dot(direction, toLight);
    const float phase = min(lerp(GetPhase(cosAngle, 0.15), GetPhase(cosAngle, 0.8), 0.35), 6.0);
    const float3 light = highLight.rgb * (0.25 + 0.3 * phase) + skylight.rgb * 0.45;
    // Far away they fade into the haze, as the low clouds do.
    const float haze = exp(-distance * max(settings.y, 0.05) / (HazeDistance * 4.0));
    return SeeThinLayer(cloudColor.rgb * light, depth, altitude, transmittance) * haze;
}

// How thick the puffs of altocumulus are at a point, from 0 to 1, for the threshold their field has to rise above: each
// is a mound, thin at its edge, thick in the middle, and lumpy where small billows ride on it.
float GetPuffThickness(float2 position, float2 dx, float2 dy, float threshold) {
    const float2 cellTile = float2(PuffSize * 16.0, PuffSize * 22.0);
    const float cells = SampleLayer(position, dx, dy, cellTile, 0.0).g;
    const float small = SampleLayer(position, dx, dy, cellTile * 0.43, 0.37).g;
    const float lumps = SampleLayer(position, dx, dy, cellTile * 0.12, 0.21).b;
    // Billows fray the edge, as they lump the inside, until a pixel spans too many of them to tell them apart; edges
    // that a pixel spans are wide, not a staircase.
    const float footprint = max(length(dx), length(dy)) / PuffSize;
    const float puffs = 0.7 * cells + 0.3 * small + (lumps - 0.5) * 0.06 * (1.0 - saturate(footprint * 4.0));
    const float core = saturate((puffs - threshold) / max(1.0 - threshold, 0.05));
    return smoothstep(0.0, 0.7 + footprint * 1.5, core) * (0.4 + 0.6 * core) * lerp(0.7, 1.15, lumps) * 0.5;
}

// Rounded cloudlets at mid levels, in rows across the wind, in patches with ragged edges; as they spread they join into
// a gray veil that the sun shows through as through frosted glass. A puff toward the light shades the one behind it.
float4 GetAltocumulus(float3 direction, float3 toLight, float3 transmittance) {
    const float altitude = layerPlacement.x;
    const float distance = GetThinLayerDistance(altitude, direction.y);
    const float2 position = ToWindFrame(view.xz + direction.xz * max(distance, 0.0) - cloudMotion.xy * AltocumulusWind);
    const float2 dx = ddx(position);
    const float2 dy = ddy(position);
    const float coverage = layers.x;
    if (coverage <= 0.0 || distance <= 0.0) {
        return 0.0;
    }
    const float2 drift = float2(0.7, -0.4) * volume.w * cloudMotion.z * cloudShape.w;
    // Patches, broad ones broken up by smaller and smaller ones, so their edges are ragged at every scale.
    const float broad = SampleLayer(position, dx, dy, float2(110000.0, 80000.0), 0.25).a;
    const float middle = SampleLayer(position + drift, dx, dy, float2(32000.0, 26000.0), 0.6).r;
    const float fine = SampleLayer(position + drift, dx, dy, float2(11000.0, 9000.0), 0.1).b;
    const float field = 0.5 * broad + 0.3 * middle + 0.2 * fine;
    const float edge = 1.0 - coverage * 1.15;
    const float presence = smoothstep(edge - 0.06, edge + 0.26, field);
    if (presence <= 0.0) {
        return 0.0;
    }
    // Cells a little longer across the wind than along it, their rows bent by the flow, with smaller puffs between.
    const float2 flow = (float2(SampleLayerLevel(position + drift, float2(16000.0, 16000.0), 0.31, 2.0).r,
                                SampleLayerLevel(position + drift, float2(16000.0, 16000.0), 0.77, 2.0).r) -
                         0.5) *
                        PuffSize * 1.1;
    const float2 warped = position + drift + flow;
    // Where a pixel spans many puffs, it shows their average, which does not shimmer; their edges blur before that.
    const float footprint = max(length(dx), length(dy)) / PuffSize;
    const float far = smoothstep(0.2, 0.9, footprint);
    // Puffs of every size, the larger where the patches are thickest, so they do not line up as a grid.
    const float threshold = 1.0 - presence * lerp(0.55, 1.0, coverage) + (0.5 - fine) * 0.22;
    // Puffs only form where the patch is thick enough, not as lone specks at its fringe.
    const float forming = smoothstep(0.4, 0.75, presence);
    const float puff = lerp(GetPuffThickness(warped, dx, dy, threshold) * forming, presence * 0.25, far);
    const float sheet = smoothstep(0.45, 1.0, coverage) * presence * lerp(0.5, 1.0, fine);
    const float thickness = max(puff, sheet);
    const float layerCos = abs((PlanetRadiusMeters + view.y) * direction.y + distance) /
                           (PlanetRadiusMeters + altitude);
    // A puff seen at a slant crosses more of itself, but only as much as it is wide.
    const float depth = AltocumulusDepth * thickness / max(layerCos, 0.3);
    // The puff a little toward the light, about half one away, which shades the one behind it: a puff is lit on its
    // sunward side, and dark where the next stands between it and the sun.
    const float2 toward = ToWindFrame(toLight.xz) / max(length(toLight.xz), 0.2) * (PuffSize * 0.5);
    const float shading = lerp(GetPuffThickness(warped + toward, dx, dy, threshold) * forming, presence * 0.25, far);
    const float shade = max(shading, sheet);
    const float lightDepth =
        AltocumulusDepth * (1.7 * thickness + 0.8 * max(shade - thickness * 0.3, 0.0)) / max(toLight.y, 0.15);
    const float cosAngle = dot(direction, toLight);
    const float3 ground = groundColor.rgb * groundLight.rgb;
    const float3 light =
        midLight.rgb * (GetScattering(lightDepth, cosAngle) + 0.05) + skylight.rgb * 0.45 + ground * 0.12;
    const float haze = exp(-distance * max(settings.y, 0.05) / (HazeDistance * 2.0));
    return SeeThinLayer(cloudColor.rgb * light, depth, altitude, transmittance) * haze;
}

// Hashes from 0 to 1 made only of arithmetic, so every backend gives the same ones.
float Hash(float2 p) {
    float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

float Hash(float3 p) {
    p = frac(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return frac((p.x + p.y) * p.z);
}

float ValueNoise(float2 p) {
    const float2 cell = floor(p);
    const float2 f = p - cell;
    const float2 u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(Hash(cell), Hash(cell + float2(1.0, 0.0)), u.x),
                lerp(Hash(cell + float2(0.0, 1.0)), Hash(cell + float2(1.0, 1.0)), u.x), u.y);
}

// Fractal noise, from 0 to 1 and about a half on average, with octaves turned from one another so their grids do not
// line up.
float FractalNoise(float2 p, int octaves) {
    float sum = 0.0;
    float amplitude = 0.5;
    float total = 0.0;
    for (int i = 0; i < 6; ++i) {
        if (i >= octaves) {
            break;
        }
        sum += ValueNoise(p) * amplitude;
        total += amplitude;
        p = float2(0.8 * p.x - 0.6 * p.y, 0.6 * p.x + 0.8 * p.y) * 2.03 + 17.0;
        amplitude *= 0.5;
    }
    return sum / total;
}

float3 Rotate(float3 v, float3 axis, float angle) {
    const float s = sin(angle);
    const float c = cos(angle);
    return v * c + cross(axis, v) * s + axis * dot(axis, v) * (1.0 - c);
}

// How bright a star of the brightest kind is, and how bright the moon and its glow are, before the exposure.
static const float StarBrightness = 0.5;
static const float MoonBrightness = 0.9;
static const float MoonGlowBrightness = 0.04;

// Stars a pixel or so wide, most of them faint, scattered over cells of the turning sky, one at most in each.
float3 GetStars(float3 direction) {
    if (stars.x <= 0.0 || stars.y <= 0.0) {
        return 0.0;
    }
    const float Cells = 220.0;
    const float3 p = Rotate(direction, starAxis.xyz, -stars.z) * Cells;
    const float3 cell = floor(p);
    if (Hash(cell) > stars.y * 0.06) {
        return 0.0;
    }
    const float3 jitter = float3(Hash(cell + 17.1), Hash(cell + 31.7), Hash(cell + 47.3));
    const float3 center = normalize(cell + 0.25 + jitter * 0.5);
    // Their distance to the star across the sky, in cells, against the width of a pixel there.
    const float offset = length(cross(center, p / Cells)) * Cells;
    const float pixel = max(length(fwidth(p)), 1e-4);
    // Seen from too far for a cell to cover a pixel, a star spreads its light over the pixel instead.
    const float spot = exp(-offset * offset / (pixel * pixel * 0.7)) * saturate(1.0 / (pixel * pixel));
    const float magnitude = 0.04 + pow(Hash(cell + 5.3), 7.0);
    const float twinkle = 0.75 + 0.25 * sin(stars.w * (1.3 + 3.0 * jitter.x) + jitter.y * 6.2831853);
    const float3 tint = lerp(float3(0.72, 0.82, 1.0), float3(1.0, 0.86, 0.7), jitter.z);
    return tint * (spot * magnitude * twinkle * stars.x * StarBrightness);
}

// A full moon toward the direction, opposite the sun, its seas darker, with a faint glow around it; disc says how much of the pixel it
// covers.
float3 GetMoon(float3 direction, float3 toMoon, out float disc) {
    disc = 0.0;
    const float size = moon.x;
    if (size <= 0.0 || moon.y <= 0.0) {
        return 0.0;
    }
    const float3 away = direction - toMoon;
    const float r = length(away) / size;
    const float glow = MoonGlowBrightness * (exp(-r * r / 12.0) + 0.3 / (1.0 + r * r / 30.0));
    float3 light = float3(0.82, 0.88, 1.0) * glow;
    if (r < 1.2) {
        const float3 up = abs(toMoon.y) < 0.99 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        const float3 right = normalize(cross(up, toMoon));
        const float3 top = cross(toMoon, right);
        const float2 local = float2(dot(away, right), dot(away, top)) / size;
        disc = 1.0 - smoothstep(1.0 - max(fwidth(r), 1e-3) * 1.5, 1.0, r);
        const float limb = sqrt(saturate(1.0 - r * r));
        const float seas = smoothstep(0.45, 0.65, FractalNoise(local * 1.6 + 3.0, 4));
        const float albedo = (0.95 - 0.35 * seas) * (0.65 + 0.35 * limb);
        light = lerp(light, float3(0.93, 0.95, 1.0) * albedo * MoonBrightness, disc);
    }
    return light * moon.y;
}

float4 main(Input input) : SV_Target0 {
    const float3 direction = normalize(input.direction.xyz / input.direction.w);
    const float3 toSun = sunDirection.xyz;
    if (capture.x > 0.5) {
        return float4(GetCapturedLight(direction, toSun), 1.0);
    }
    float3 transmittance;
    float3 color;
    const float sunRadius = settings.x;
    const bool hasSun = sunDirection.w > 0.5 && sunRadius > 0.0;
    const bool hdr = settings.w > 0.5;

    // Without bloom, the sun's glow, from light that crossed the air toward it, in glow radii from its center. It
    // spills below the horizon too, over the haze there.
    float3 glow = 0.0;
    if (hasSun && !hdr) {
        const float glowDistance = length(direction - toSun) / GlowRadius;
        glow = sunLight.rgb * (GlowBrightness * exp(-glowDistance * glowDistance / 9.0) +
                               HaloBrightness / (1.0 + glowDistance * glowDistance / 16.0));
    }

    const float3 level = float3(direction.x, 0.0, direction.z);
    const float3 horizon = dot(level, level) > 1e-8 ? normalize(level) : float3(1.0, 0.0, 0.0);
    const float3 skyLight = GetSkyLight(direction.y >= 0.0 ? direction : horizon, toSun, transmittance);

    // The thin layers of clouds, the higher behind the lower, in front of what lies beyond the air, and behind most
    // of it, which is below them. Worked out for every pixel, so their noise filters by its derivatives everywhere.
    const float3 toLight = toCloudLight.xyz;
    const float4 cirrus = GetCirrus(direction, toLight, transmittance);
    const float4 altocumulus = GetAltocumulus(direction, toLight, transmittance);
    const float aboveHorizon = direction.y >= 0.0 ? 1.0 : 0.0;
    const float4 clouds = (altocumulus + cirrus * (1.0 - altocumulus.a)) * aboveHorizon;
    const float beyond = (cirrus.a * exp(-layerPlacement.y * 0.001 / RayleighHeight) * (1.0 - altocumulus.a) +
                          altocumulus.a * exp(-layerPlacement.x * 0.001 / RayleighHeight)) *
                         aboveHorizon;

    if (direction.y >= 0.0) {
        float3 light = skyLight * (1.0 - beyond) + glow + clouds.rgb;
        // Stars and the moon come out once the sun has set, as the twilight darkens, dimmed by the air in front of
        // them and hidden by clouds.
        const float night = sunDirection.w > 0.5 ? saturate((-0.035 - toSun.y) / 0.15) : 1.0;
        if (night > 0.0) {
            float disc = 0.0;
            float3 moonLight = 0.0;
            if (sunDirection.w > 0.5) {
                moonLight = GetMoon(direction, -toSun, disc);
            }
            light += (GetStars(direction) * (1.0 - disc) + moonLight) * night * transmittance * (1.0 - clouds.a);
        }
        color = Expose(light);
    } else {
        // The ground fades in below the horizon out of the haze there, so the two meet without a line.
        const float3 haze = Expose(skyLight + glow);
        const float3 ground = groundColor.rgb * groundLight.rgb;
        color = lerp(haze, ground, 1.0 - exp(direction.y / HorizonFade));
    }

    // The disc, with an edge as wide as a pixel, over the sky in front of it. Its light is what crossed the air, so it
    // reddens and fades as the sun sets, and the thin clouds in front of it dim it.
    const float brightest = max(max(sunLight.r, sunLight.g), sunLight.b);
    const float fromCenter = length(direction - toSun) / max(sunRadius, 1e-6);
    // Outside the branch, where every pixel around takes part in the derivative. A disc only a few pixels wide keeps
    // its middle solid.
    const float edge = clamp(fwidth(fromCenter) * 1.5, 1e-3, 0.5);
    if (hasSun && direction.y >= 0.0 && brightest > 0.0 && fromCenter < 1.5) {
        const float disc = (1.0 - smoothstep(1.0 - edge, 1.0, fromCenter)) * (1.0 - clouds.a);
        const float mu = sqrt(saturate(1.0 - fromCenter * fromCenter));
        const float3 limb = (1.0 - SunLimbDarkening * (1.0 - mu)) / (1.0 - SunLimbDarkening / 3.0);
        if (hdr) {
            const float scale = min(1.0 / (sunRadius * sunRadius), SunDiscMaxBrightness);
            color += sunLight.rgb * limb * (scale * settings.z * disc);
        } else {
            // Its brightness alone would burn out to white, so it shows the hue of its light at full brightness:
            // white at noon and orange at sunset, fading out with the sunlight compared to the sun's own brightness.
            const float source = max(max(sunColor.r, sunColor.g), sunColor.b);
            const float opacity = disc * saturate(4.0 * brightest / max(source, 1e-4));
            color = lerp(color, 1.0 - exp(-sunLight.rgb / brightest * 8.0), opacity);
        }
    }
    // Fog toward the horizon, as for a surface infinitely far away.
    color = ApplyFog(color, direction * 1e5);
    return float4(Dither(color, input.position.xy), 1.0);
}
