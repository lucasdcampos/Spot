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

// The thin layers of clouds: how many meters their noise spans, cirrus' along the wind and across it, and how much
// light they take where they are thickest, seen straight up.
static const float2 CirrusTile = float2(24000.0, 7000.0);
static const float AltocumulusTile = 11000.0;
static const float CirrusDepth = 0.7;
static const float AltocumulusDepth = 5.0;
// How much faster than the low clouds the wind carries them, as winds strengthen with height.
static const float AltocumulusWind = 1.15;
static const float CirrusWind = 1.4;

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

// Where a point of a thin layer lies on its noise: along the wind and across it, in tiles.
float2 ToLayerUv(float2 position, float2 tile) {
    const float2 wind = layers.zw;
    return float2(dot(position, wind), dot(position, float2(-wind.y, wind.x))) / tile;
}

// A thin layer seen through the air in front of it: the light it scatters toward the viewer, its opacity in w, both
// before the exposure. Most of the sky's blue comes from the air below it, which stays in front of it, and its light
// crosses that air, which dims and reddens it toward the horizon.
float4 SeeThinLayer(float3 cloudLight, float opticalDepth, float altitude, float3 transmittance) {
    const float opacity = 1.0 - exp(-opticalDepth);
    const float below = 1.0 - exp(-altitude * 0.001 / RayleighHeight);
    return float4(cloudLight * pow(max(transmittance, 1e-4), below) * opacity, opacity);
}

// Streaks of ice, high up, drawn out along the wind, in patches that come and go; where they spread they join into a
// faint veil. Ice scatters light forward more than water does, so they glow around the sun.
float4 GetCirrus(float3 direction, float3 toLight, float3 transmittance) {
    const float altitude = layerPlacement.y;
    const float distance = GetThinLayerDistance(altitude, direction.y);
    const float2 position = view.xz + direction.xz * max(distance, 0.0) - cloudMotion.xy * CirrusWind;
    const float2 uv = ToLayerUv(position, CirrusTile);
    const float2 dx = ddx(uv);
    const float2 dy = ddy(uv);
    const float coverage = layers.y;
    if (coverage <= 0.0 || distance <= 0.0) {
        return 0.0;
    }
    const float patches = layerNoise.SampleGrad(layerSampler, uv * 0.31 + 0.5, dx * 0.31, dy * 0.31).a;
    const float presence = smoothstep(1.0 - coverage * 1.2, 1.4 - coverage * 1.2, patches);
    // Soft tufts, longer along the wind than across, which strands fill, bent into hooks and curls by the wind's
    // eddies, and between them a faint veil where they spread.
    const float2 stretch = float2(1.3, 1.6);
    const float tufts = layerNoise.SampleGrad(layerSampler, uv * stretch + 0.13, dx * stretch, dy * stretch).b;
    const float2 bend = float2(0.02, 0.12) * (tufts - 0.5) + float2(0.0, 0.05) * (patches - 0.5);
    const float4 noise = layerNoise.SampleGrad(layerSampler, uv + bend, dx, dy);
    const float tuft = smoothstep(0.4, 0.95, tufts);
    const float strands = lerp(0.25, 1.0, smoothstep(0.3, 0.95, noise.r));
    const float veil = smoothstep(0.4, 1.0, noise.b) * coverage * coverage;
    const float layerCos = abs((PlanetRadiusMeters + view.y) * direction.y + distance) /
                           (PlanetRadiusMeters + altitude);
    const float depth = CirrusDepth * presence * (tuft * tuft * strands + 0.25 * veil) / max(layerCos, 0.25);
    const float cosAngle = dot(direction, toLight);
    const float phase = min(lerp(GetPhase(cosAngle, 0.15), GetPhase(cosAngle, 0.8), 0.35), 12.0);
    const float3 light = highLight.rgb * (0.25 + 0.3 * phase) + skylight.rgb * 0.45;
    // Far away they fade into the haze, as the low clouds do.
    const float haze = exp(-distance * max(settings.y, 0.05) / (HazeDistance * 4.0));
    return SeeThinLayer(cloudColor.rgb * light, depth, altitude, transmittance) * haze;
}

// Small puffs at mid levels, in rows across the wind, in patches; as they spread they join into a gray veil that the
// sun shows through as through frosted glass. A puff toward the light shades the one behind it.
float4 GetAltocumulus(float3 direction, float3 toLight, float3 transmittance) {
    const float altitude = layerPlacement.x;
    const float distance = GetThinLayerDistance(altitude, direction.y);
    const float2 position = view.xz + direction.xz * max(distance, 0.0) - cloudMotion.xy * AltocumulusWind;
    const float2 uv = ToLayerUv(position, AltocumulusTile);
    const float2 dx = ddx(uv);
    const float2 dy = ddy(uv);
    const float coverage = layers.x;
    if (coverage <= 0.0 || distance <= 0.0) {
        return 0.0;
    }
    const float2 drift = float2(0.7, -0.4) * volume.w * cloudMotion.z * cloudShape.w / AltocumulusTile;
    const float patches =
        layerNoise.SampleGrad(layerSampler, uv * 0.11 + drift * 0.11 + 0.25, dx * 0.11, dy * 0.11).a;
    const float presence = smoothstep(1.0 - coverage * 1.15, 1.3 - coverage * 1.15, patches);
    if (presence <= 0.0) {
        return 0.0;
    }
    const float4 noise = layerNoise.SampleGrad(layerSampler, uv + drift, dx, dy);
    // Where a pixel spans many puffs, it shows their average, which does not shimmer.
    const float far = smoothstep(0.008, 0.04, max(length(dx), length(dy)));
    // Puffs of every size, larger where the veil's noise is high, so they do not line up as a grid.
    const float threshold = 1.0 - presence * lerp(0.55, 1.0, coverage) + (0.5 - noise.b) * 0.2;
    const float puff = lerp(smoothstep(threshold, threshold + 0.5, noise.g), presence * 0.5, far);
    const float sheet = smoothstep(0.45, 1.0, coverage) * presence * lerp(0.5, 1.0, noise.b);
    const float thickness = max(puff, sheet);
    const float layerCos = abs((PlanetRadiusMeters + view.y) * direction.y + distance) /
                           (PlanetRadiusMeters + altitude);
    const float depth = AltocumulusDepth * thickness / max(layerCos, 0.1);
    // The puff a little toward the light, about a third of one away.
    const float2 toward = ToLayerUv(toLight.xz, AltocumulusTile) * (100.0 / max(length(toLight.xz), 0.2));
    const float shading = layerNoise.SampleGrad(layerSampler, uv + drift + toward * 0.35, dx, dy).g;
    const float shade = max(lerp(smoothstep(threshold, threshold + 0.5, shading), presence * 0.5, far), sheet);
    const float lightDepth = AltocumulusDepth * (0.5 * thickness + 0.8 * shade) / max(toLight.y, 0.15);
    const float cosAngle = dot(direction, toLight);
    const float3 ground = groundColor.rgb * groundLight.rgb;
    const float3 light =
        midLight.rgb * (GetScattering(lightDepth, cosAngle) + 0.08) + skylight.rgb * 0.6 + ground * 0.2;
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
