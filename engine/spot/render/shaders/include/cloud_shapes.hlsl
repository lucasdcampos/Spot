// Where the sky's low clouds are, of what kind and how tall, from their noise (render/cloud_noise.h): what their
// layer, their volume and the shadows they cast on surfaces share, so all three show the same clouds. Only functions
// of their arguments, so any shader can include it.
#ifndef SPOT_CLOUD_SHAPES_HLSL
#define SPOT_CLOUD_SHAPES_HLSL

// How many times finer than the shapes the billows and wisps that carve their edges are, and how many times wider the
// weather and its clusters are; none a whole number, so their textures do not repeat together.
static const float DetailScale = 3.1;
static const float WeatherScale = 0.13;
static const float ClusterScale = 0.47;
// How deep into a cloud, from 0 at its edge to 1 at its densest, the billows carve it.
static const float ErosionDepth = 0.6;
// How far the weather pushes the coverage up or down, at half coverage: enough to clear whole regions of the sky and
// to gather others into continuous masses.
static const float WeatherStrength = 1.7;
// How far the outlines of clouds are pushed about, in the noise's texture (a cloud is an eighth of it), so they are
// not the round blobs of noise cut at a level.
static const float WarpStrength = 0.04;
// The velocities, in meters per second, each field moves at relative to the wind that carries the clouds. Their
// differences reshape the clouds while they drift: the weather moves across them, so they grow where they enter a
// region it gathers clouds in and wane leaving it; the warp and the shapes of single clouds slide under the
// formations, so outlines bulge, split and merge.
static const float2 WeatherDrift = float2(-1.2, 0.7);
static const float2 WarpDrift = float2(2.1, -1.5);
static const float2 ShapeDrift = float2(-0.8, -1.6);

// Where the weather gathers clouds they cover more of the sky, and where it thins them out, less, down to clear sky:
// none at a coverage of 0 and all of it at 1.
float GetLocalCoverage(float coverage, float weather) {
    const float gathered = smoothstep(0.1, 0.9, weather) - 0.5;
    return saturate(coverage + gathered * WeatherStrength * 2.0 * min(coverage, 1.0 - coverage));
}

// How tall clouds grow where the weather left this local coverage: small and flat where they are few, towering where
// they gather.
float GetCloudGrowth(float local) {
    return smoothstep(0.2, 0.9, local);
}

// The shapes' noise above this is cloud. As the noise spreads evenly, that is about the coverage's share of the sky,
// taken a little larger for what the billows carve away, and all of it at full coverage.
float GetThreshold(float coverage) {
    return 1.0 - coverage * 1.15;
}

// How far inside a cloud a point is, from 0 at its edge to 1 where it is densest.
float GetInside(float shape, float threshold) {
    return saturate((shape - threshold) / (1.0 - threshold));
}

float2 Turn(float2 uv, float cosine, float sine) {
    return float2(cosine * uv.x - sine * uv.y, sine * uv.x + cosine * uv.y);
}

// Where a point of the clouds, in the noise's texture from the wind's origin, lies on the weather's noise.
float2 ToWeatherUv(float2 uv) {
    return Turn(uv, 0.8, 0.6) * WeatherScale;
}

// And on the weather read finer, for clusters of a few clouds within its regions.
float2 ToClusterUv(float2 uv) {
    return Turn(uv, -0.28, 0.96) * ClusterScale + float2(0.37, 0.11);
}

// Where it lies on the noise read a second time for the large formations: coarser, turned, and stretched along one
// way, so clouds also join into long streets and broad masses rather than all being alike.
float2 ToFormationUv(float2 uv) {
    return Turn(uv, 0.6, -0.8) * float2(0.29, 0.41);
}

// What the weather makes of the clouds around a point, in the noise's texture: how much of the sky they cover there,
// how heaped they are (0 sheets, 1 cumulus), and how far their outlines are pushed about, read the first time a shape
// needs it. evolution is how far a field moving at 1 m/s has moved in the texture, which reshapes them over time.
// Nearby points share it, so marches toward the light read it once.
struct CloudWeather {
    float local;
    float kind;
    float2 warp;
    bool warped;
};

CloudWeather GetCloudWeather(Texture2D<float4> noise, SamplerState noiseSampler, float2 uv, float coverage,
                             float cumulus, float evolution) {
    CloudWeather weather;
    const float regions =
        noise.SampleLevel(noiseSampler, ToWeatherUv(uv + WeatherDrift * evolution), 0.0).a;
    const float clusters =
        noise.SampleLevel(noiseSampler, ToClusterUv(uv + WeatherDrift * evolution * 0.6), 0.0).a;
    // Mostly the regions, broken into clusters, spread evenly again as CombineShapes() does.
    weather.local = GetLocalCoverage(coverage, saturate((0.65 * regions + 0.35 * clusters - 0.5) * 1.35 + 0.5));
    // Where clusters gather, the air rises: clouds heap up there and spread into sheets between.
    weather.kind = saturate(cumulus + (clusters - 0.5) * 0.6);
    weather.warp = 0.0;
    weather.warped = false;
    return weather;
}

// The clouds' shape from the noise read at both scales: the formations, broken up by the single clouds, more of the
// first for sheets, which spread with them, and more of the second for heaps, which stand apart. The mix narrows the
// noise's spread, which the contrast spreads evenly again, so coverage keeps its meaning.
float CombineShapes(float formation, float single, float kind) {
    const float share = lerp(0.72, 0.5, kind);
    const float spread = rsqrt(share * share + (1.0 - share) * (1.0 - share));
    return saturate((share * formation + (1.0 - share) * single - 0.5) * spread + 0.5);
}

// The shape at a point, at the mip level, for the weather there; the formation is read first, and the warp and the
// single clouds only where it could still make cloud.
float GetCloudShape(Texture2D<float4> noise, SamplerState noiseSampler, float2 uv, inout CloudWeather weather,
                    float evolution, float level) {
    const float formation = noise.SampleLevel(noiseSampler, ToFormationUv(uv), level).r;
    const float threshold = GetThreshold(weather.local);
    if (CombineShapes(formation, 1.0, weather.kind) <= threshold) {
        return 0.0;
    }
    if (!weather.warped) {
        const float2 at = uv * 0.6 + WarpDrift * evolution;
        weather.warp = (float2(noise.SampleLevel(noiseSampler, at, 0.0).b,
                               noise.SampleLevel(noiseSampler, at.yx + float2(0.37, 0.71), 0.0).b) -
                        0.5) *
                       WarpStrength;
        weather.warped = true;
    }
    const float single = noise.SampleLevel(noiseSampler, uv + weather.warp + ShapeDrift * evolution, level).r;
    return CombineShapes(formation, single, weather.kind);
}

// How far inside a cloud a point is, from 0 at its edge to 1 where it is densest.
float GetCloudColumn(Texture2D<float4> noise, SamplerState noiseSampler, float2 uv, inout CloudWeather weather,
                     float evolution, float level) {
    if (weather.local <= 0.0) {
        return 0.0;
    }
    return GetInside(GetCloudShape(noise, noiseSampler, uv, weather, evolution, level), GetThreshold(weather.local));
}

// How high a cloud rises, as a share of the layer's thickness, from how far inside it a point is: heaps the more the
// deeper inside one and the more the weather gathers them, sheets low and flat.
float GetCloudTop(float column, float kind, float local) {
    const float heap = (0.15 + 0.85 * sqrt(column)) * lerp(0.3, 1.0, GetCloudGrowth(local));
    const float sheet = 0.08 + 0.17 * sqrt(column);
    return lerp(sheet, heap, kind);
}

// The clouds' density seen as a layer: their column, with the thin outer parts carved into rounded lumps by the
// billows, or frayed into wisps for soft clouds; an overcast sky keeps them whole.
float GetDensity(float column, float4 detail, float coverage, float softness) {
    const float carving = lerp(detail.g, detail.b, softness * softness);
    const float erosion = (1.0 - carving) * ErosionDepth * (1.0 - pow(coverage, 4.0));
    return saturate((column - erosion) / (1.0 - erosion));
}

#endif
