// The scene's depth and the clouds' noises come first, then the atmosphere's tables.
#define SKY_TABLES_TEXTURE0 t3
#define SKY_TABLES_SAMPLER0 s3
#define SKY_TABLES_TEXTURE1 t4
#define SKY_TABLES_SAMPLER1 s4
#include "sky.hlsl"
#include "clouds.hlsl"
#define CLOUD_FRAME_REGISTER b3
#include "clouds_volume.hlsl"

// The sky's low clouds as a volume, marched at half the view's size: each ray crosses the layer, from its base up to
// its top, until the scene's surfaces, and adds up the light the clouds along it scatter toward the camera and how much
// of what is behind them they hide. Where they are, the layer's shapes and the weather say how tall they rise and
// whether they heap up or spread into sheets, and noise in three dimensions carves them into billows. Each frame
// starts the rays a little further along, which the frames before even out (clouds_resolve.frag.hlsl).

Texture2D<float> sceneDepth : register(t0, space2);
SamplerState sceneDepthSampler : register(s0, space2);
Texture3D<float4> volumeNoise : register(t1, space2);
SamplerState volumeSampler : register(s1, space2);
// render/cloud_noise.h tells what each channel of both holds.
Texture2D<float4> cloudNoise : register(t2, space2);
SamplerState cloudSampler : register(s2, space2);

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// Rays take a step every StepLength meters through the clouds, at least MIN_STEPS and at most MAX_STEPS of them, so
// short crossings of the layer, as overhead, cost less than long ones toward the horizon.
#define MIN_STEPS 20
#define MAX_STEPS 40
#define LIGHT_STEPS 4
static const float StepLength = 60.0;
// How far a ray is marched through the clouds at most, and how far away they may start, in meters.
static const float MaxMarch = 20000.0;
static const float MaxStart = 90000.0;
// How much light a meter of cloud at its densest takes, at a density of 1: about what a cumulus does.
static const float Extinction = 0.06;
// The clouds' density is built in three levels, each only within what the one above made:
//   macrostructure  where clouds are, of what kind, how large, how tall and how grouped: the weather, the layer's
//                   shapes (cloud_shapes.hlsl) and the volume noise's swells, the smooth blue channel, a third of a
//                   wave across a cloud
//   mesostructure   bulges, cavities and uneven density inside the formations: its billows, the red channel
//   microstructure  erosion, turbulence and fine detail at the edges: its fine billows, the green channel, swirled by
//                   the billows
// Each finer level fades out where a pixel spans more than one of its waves, as the volume noise has no mipmaps. It
// then takes what it would on average, which is known since the noise is equalized, so clouds keep the same mass and
// silhouette near and far. Scales are in waves across a cloud; depths say how far into a cloud each level carves.
// Sheets are carved less than heaps, which are all billows.
static const float MacroSwellScale = 0.3;
static const float MacroSwellDepth = 0.4;
// How far the swells lift and lower the underside of a cloud, as a share of the layer's height.
static const float BaseRagged = 0.1;
static const float MesoScale = 1.1;
static const float MesoBaseDepth = 0.32;
static const float MesoTopDepth = 0.7;
static const float MesoThinning = 0.65;
static const float MicroScale = 4.3;
static const float MicroDepth = 0.4;
static const float MicroThinning = 0.4;
static const float MicroSwirl = 0.35;
// How far downwind the wind carries the top of a cloud from its base, per meter it rises: tall clouds lean.
static const float Shear = 0.12;
// How fast the billows and the fine billows rise through the clouds, in meters per second: clouds churn as they drift.
static const float BillowRise = 2.5;
static const float ChurnRise = 6.0;
// The share of the layer's height that rays toward the light cross to find what shades a point, and how much more
// than the view's the light's way through a cloud dims it: the thick middle of a large cloud lies in its own shade.
static const float LightReach = 0.8;
static const float LightExtinction = 1.6;
// The share of the sunlight a cloud field scatters about inside itself and from cloud to cloud, which reaches even
// the sides and bases the sun does not, as part of the light from all around.
static const float BouncedSunlight = 0.08;

// What is left of a density once noise takes the amount from it, spread back over 0 to 1.
float Erode(float density, float amount) {
    return saturate((density - amount) / max(1.0 - amount, 1e-3));
}

// How much of a level's effect shows where a pixel spans the clouds of the footprint, for noise of so many waves
// across a cloud: all of it while a wave spans a few pixels, none once a pixel spans a wave.
float GetLevelDetail(float footprint, float waves) {
    return saturate(1.5 - footprint * waves * 1.5);
}

// Where a point of the layer, in clouds, lies in the volume noise, rising through the clouds at the speed, in meters
// per second, over time.
float3 GetVolumePoint(float2 position, float altitude, float rise) {
    return float3(position.x, altitude / cloudShape.w - rise * volume.w * cloudMotion.z, position.y);
}

// The macrostructure: where clouds are, of what kind, how large and how tall. The weather says how much of the sky
// clouds cover there and how heaped they are; the layer's shapes, read as large formations and single clouds, where
// they are, and the deeper inside one, the higher a heap rises from its flat base, while sheets stay low; the swells
// raise some parts into towers and hollow others out. Also gives how far up its own height the point is.
float GetMacroDensity(float2 position, float altitude, float lod, inout CloudWeather weather, bool fine,
                      out float upper) {
    upper = 0.0;
    const float height = (altitude - layer.y) / (layer.z - layer.y);
    if (height <= 0.0 || height >= 1.0) {
        return 0.0;
    }
    const float2 uv = position / cloudMotion.z;
    const float column = GetCloudColumn(cloudNoise, cloudSampler, uv, weather, volume.w, lod);
    if (column <= 0.0) {
        return 0.0;
    }
    // Each cloud has its own base and height, so the point is measured from its underside, not from the layer's.
    // What only shades takes the cloud the point was marched in for its own, and leaves out its lumps.
    const CloudExtent extent = GetCloudExtent(cloudNoise, cloudSampler, uv, column, weather, lod, fine, true);
    // The swells are a third of a wave across a cloud, so a pixel never spans one: they are always there. They also
    // lift and lower the underside, so it is not a plane.
    const float swell =
        volumeNoise.SampleLevel(volumeSampler, GetVolumePoint(position, altitude, 0.0) * MacroSwellScale, 0.0).b;
    const float rise = height - extent.bottom + (swell - 0.5) * BaseRagged;
    if (rise <= 0.0) {
        return 0.0;
    }
    const float top = (extent.top - extent.bottom) * lerp(0.6, 1.2, swell);
    upper = saturate(rise / max(top, 1e-3));
    // Heaps sit on a flat base that sets in within a few meters and round off toward their tops; sheets have softer
    // bases and flatter tops.
    const float base = smoothstep(0.0, lerp(0.04, 0.012, weather.kind), rise);
    const float rounding = lerp(0.6, 0.3, weather.kind);
    // An overcast sky is one sheet, as dense in its thin parts as nearly in its thick ones, which nothing carves
    // through.
    const float overcast = pow(weather.local, 4.0);
    const float filled = lerp(column, 0.4 + 0.6 * column, overcast);
    const float density = filled * base * (1.0 - smoothstep(top * rounding, top, rise));
    return Erode(density, (1.0 - swell) * MacroSwellDepth * lerp(0.5, 1.0, weather.kind) * (1.0 - 0.8 * overcast));
}

// The mesostructure: the billows raise bulges and dig cavities, little at the base and more toward the top, and thin
// the inside unevenly. Gives the billows read, which swirl the microstructure.
float ApplyMesostructure(float density, float2 position, float altitude, float upper, CloudWeather weather,
                         float footprint, out float4 billows) {
    const float detail = GetLevelDetail(footprint, MesoScale * 4.0);
    billows = volumeNoise.SampleLevel(volumeSampler, GetVolumePoint(position, altitude, BillowRise) * MesoScale, 0.0);
    // Equalized, the billows are a half on average.
    const float billow = lerp(0.5, billows.r, detail);
    const float depth = lerp(MesoBaseDepth, MesoTopDepth, upper) * lerp(0.35, 1.0, weather.kind) *
                        (1.0 - 0.6 * pow(weather.local, 4.0));
    density = Erode(density, (1.0 - billow) * depth);
    return density * lerp(1.0 - MesoThinning, 1.0, billow);
}

// The microstructure: fine billows, swirled by the billows as turbulence would, fray the edges into wisps and leave
// thinner pockets.
float ApplyMicrostructure(float density, float2 position, float altitude, float4 billows, float footprint) {
    const float detail = GetLevelDetail(footprint, MicroScale * 8.0);
    const float3 swirled =
        GetVolumePoint(position, altitude, ChurnRise) * MicroScale + (billows.rgb - 0.5) * MicroSwirl;
    const float fray = lerp(0.5, volumeNoise.SampleLevel(volumeSampler, swirled, 0.0).g, detail);
    density = Erode(density, (1.0 - fray) * MicroDepth);
    return density * lerp(1.0 - MicroThinning, 1.0, fray);
}

// How dense the cloud is at a point, from 0 to 1, from its macrostructure down, for the weather around it; footprint is
// the clouds a pixel spans there. The wind carries the upper parts of the layer farther, so what is at a point is found
// upwind of it by its height. What only shades leaves out the microstructure, which would not change its shade.
float GetCloudDensity(float2 position, float altitude, float lod, float footprint, inout CloudWeather weather,
                      bool fine, out float upper) {
    position -= layers.zw * ((altitude - layer.y) * Shear / cloudShape.w);
    float density = GetMacroDensity(position, altitude, lod, weather, fine, upper);
    if (density <= 0.0) {
        return 0.0;
    }
    float4 billows;
    density = ApplyMesostructure(density, position, altitude, upper, weather, footprint, billows);
    if (fine && density > 0.0) {
        density = ApplyMicrostructure(density, position, altitude, billows, footprint);
    }
    return density;
}

// How high above the ground a point along the ray is, in meters, without the rounding of differences of radii.
float GetAltitude(float distance, float mu) {
    const float height = layer.x;
    const float r = CloudsPlanetRadius + height;
    const float squared = height * (2.0 * CloudsPlanetRadius + height) + 2.0 * r * mu * distance + distance * distance;
    return squared / (sqrt(r * r + 2.0 * r * mu * distance + distance * distance) + CloudsPlanetRadius);
}

float4 main(Input input) : SV_Target0 {
    const float3 direction = GetRayDirection(input.uv);
    // How many radians of the view a pixel of this image spans.
    const float spread = length(ddx(direction)) + length(ddy(direction));
    const float coverage = cloudShape.x;
    const int2 pixel = min(int2(input.uv * viewSize.xy), int2(viewSize.xy) - 1);
    const float sceneDistance = GetSceneDistance(input.uv, sceneDepth.Load(int3(pixel, 0)));
    float2 segment;
    if (coverage <= 0.0 || !GetCloudSegment(layer.x, layer.y, layer.z, direction.y, segment) ||
        segment.x > min(sceneDistance, MaxStart)) {
        return 0.0;
    }
    segment.y = min(min(segment.y, sceneDistance), segment.x + MaxMarch);
    const float span = segment.y - segment.x;
    // Inside the layer, what is near fills most of the view, so the steps start short and grow away from the camera.
    const bool inside = segment.x <= 0.0;
    const float size = cloudShape.w;

    float3 toLight;
    const float3 light = GetCloudLight(toLight);
    const float cosAngle = dot(direction, toLight);
    const float3 ground = groundColor.rgb * groundLight.rgb;
    // The sky toward the horizon in the ray's direction, which far clouds take on as the air between them and the
    // camera thickens, losing their contrast before they fade into it.
    float3 skyTransmittance;
    const float3 hazeLight =
        GetSkyLight(normalize(float3(direction.x, max(direction.y, 0.02), direction.z)), sunDirection.xyz,
                    skyTransmittance);
    const float reach = (layer.z - layer.y) * LightReach;
    // Interleaved gradient noise, turned each frame, so the steps the rays skip differ from frame to frame.
    const float jitter =
        frac(52.9829189 * frac(dot(input.position.xy, float2(0.06711056, 0.00583715))) + volume.y * 0.618034);

    float transmittance = 1.0;
    float3 scattered = 0.0;
    float opacity = 0.0;
    float weightedDistance = 0.0;
    float weight = 0.0;
    const int steps = clamp(int(ceil(span / StepLength)), MIN_STEPS, MAX_STEPS);
    for (int i = 0; i < steps; ++i) {
        const float along = (i + jitter) / steps;
        const float distance = segment.x + span * (inside ? along * along : along);
        const float stepLength = span * (inside ? 2.0 * max(along, 0.5 / steps) : 1.0) / steps;
        const float altitude = GetAltitude(distance, direction.y);
        const float2 position = (view.xz + direction.xz * distance - cloudMotion.xy) / size;
        CloudWeather weather =
            GetCloudWeather(cloudNoise, cloudSampler, position / cloudMotion.z, coverage, volume.z, volume.w);
        if (weather.local <= 0.0) {
            continue;
        }
        // The clouds a pixel spans there, which picks the noise's mip level and fades the billows out.
        const float footprint = distance * spread / size;
        const float lod = log2(max(footprint * cloudMotion.w, 1.0));
        float height;
        const float density = GetCloudDensity(position, altitude, lod, footprint, weather, true, height);
        if (density <= 0.0) {
            continue;
        }
        // How much cloud lies between the point and the light, in steps growing away from it, under the same weather.
        float lightDepth = 0.0;
        float previous = 0.0;
        for (int j = 1; j <= LIGHT_STEPS; ++j) {
            const float farther = reach * (j * j) / (LIGHT_STEPS * LIGHT_STEPS);
            const float middle = (previous + farther) * 0.5;
            float lit;
            lightDepth += GetCloudDensity(position + toLight.xz * middle / size, altitude + toLight.y * middle,
                                          lod + 1.0, footprint * 2.0, weather, false, lit) *
                          (farther - previous);
            previous = farther;
        }
        lightDepth *= Extinction * LightExtinction * cloudShape.y;
        const float sigma = density * cloudShape.y * Extinction;
        // Seen away from the light, the sunlit side darkens in its folds, where little cloud has scattered light
        // toward the camera yet ("powder", Schneider 2015).
        const float folds = 1.0 - exp(-2.0 * (lightDepth + sigma * 60.0));
        const float powder = lerp(1.0, folds, 0.6 * saturate(0.5 - 0.5 * cosAngle));
        // The sky lights their tops, and the ground, more faintly, their bases (each cloud's own, as they stand at
        // different heights), which the cloud above shades a little;
        // dense pockets let less of it in than thin ones. Sunlight scattered about the clouds adds to it, so no side
        // of a cloud by day is black.
        const float3 ambient =
            (lerp(ground, skylight.rgb, height) * lerp(0.75, 1.0, height) + light * BouncedSunlight) *
            lerp(1.0, 0.8, density);
        const float air = distance * max(settings.y, 0.05) / HazeDistance;
        const float3 radiance = lerp(cloudColor.rgb * (light * GetScattering(lightDepth, cosAngle) * powder + ambient),
                                     hazeLight, 1.0 - exp(-air * 1.2));

        const float stepTransmittance = exp(-sigma * stepLength);
        const float share = transmittance * (1.0 - stepTransmittance);
        // Farther still, they fade into the haze, which the sky behind them shows: slowly at first, so the near ones
        // keep their shape while taking on its color, and to nothing before the farthest the rays reach.
        const float haze = exp(-0.6 * air * air) * (1.0 - smoothstep(MaxStart * 0.6, MaxStart, distance));
        scattered += radiance * share * haze;
        opacity += share * haze;
        weightedDistance += distance * share;
        weight += share;
        transmittance *= stepTransmittance;
        if (transmittance < 0.01) {
            break;
        }
    }
    if (opacity <= 0.0) {
        return 0.0;
    }
    float3 color = Expose(scattered / opacity);
    color = ApplyFog(color, direction * (weightedDistance / weight));
    return float4(color * opacity, opacity);
}
