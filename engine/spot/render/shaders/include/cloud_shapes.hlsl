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

// How the clouds differ from one another. Each has its own height and its own base, from two fields read from the
// weather's noise at about a cloud's width, and the lumps of its top come from the billows. The scales multiply the
// noise's texture coordinates (a cloud is an eighth of it, and the weather's noise has 2 and 4 waves across it), none a
// whole number, so the fields do not line up with the shapes or repeat with them.
static const float HeightScale = 2.3;
static const float BaseScale = 1.25;
static const float LumpScale = 3.1;
// How far, as a share of the layer's thickness, the base of a cloud may stand above the layer's altitude, and how far
// it wavers about where it is.
static const float BaseLift = 0.4;
static const float BaseWaver = 0.05;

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
    // How tall, and how high up, the cloud the weather was first asked about is, which what is near it shares: read the
    // first time a cloud's extent needs it (see GetCloudExtent()).
    float2 character;
    bool characterKnown;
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
    weather.character = 0.5;
    weather.characterKnown = false;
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

// Where a cloud's underside and its top are over a point, as shares of the layer's thickness above its altitude.
struct CloudExtent {
    float bottom;
    float top;
};

// The extent of the cloud over a point, from how far inside it the point is and what the weather makes of the clouds
// there. Heaps rise the higher the deeper inside one, the more the weather gathers them and the taller their own field
// says, and have lumps for tops; sheets stay low and flat. Each cloud's base stands where its own field puts it, so
// neighbors are not level, and wavers a little about that. With reuse, a cloud's own fields are those first read for
// this weather (the cloud a march started in, which the samples around it share), not read again at each point; without
// lumps the tops are smooth, for what only shades.
CloudExtent GetCloudExtent(Texture2D<float4> noise, SamplerState noiseSampler, float2 uv, float column,
                           inout CloudWeather weather, float level, bool lumpy, bool reuse) {
    float2 character = weather.character;
    if (!reuse || !weather.characterKnown) {
        character = float2(noise.SampleLevel(noiseSampler, Turn(uv, 0.77, -0.64) * HeightScale + 0.21, level).a,
                           noise.SampleLevel(noiseSampler, Turn(uv, -0.5, 0.87) * BaseScale + 0.64, level).a);
        if (reuse) {
            weather.character = character;
            weather.characterKnown = true;
        }
    }
    const float tall = character.x;
    const float high = character.y;
    float2 billows = 0.5;
    if (lumpy) {
        billows = noise.SampleLevel(noiseSampler, uv * LumpScale + 0.19, level).gb;
    }
    const float growth = lerp(0.35, 1.0, GetCloudGrowth(weather.local));
    // Most are low and a few tower, the more where the weather gathers them.
    const float tallness = growth * (0.18 + 0.82 * pow(tall, 1.6));
    const float heap = tallness * (0.2 + 0.8 * sqrt(column)) * lerp(0.7, 1.15, billows.x);
    const float sheet = (0.05 + 0.1 * sqrt(column)) * lerp(0.6, 1.0, tall);
    // Under an overcast sky they are one deck, thick everywhere, with a level base.
    const float overcast = pow(weather.local, 4.0);
    const float height = max(lerp(sheet, heap, weather.kind), overcast * lerp(0.55, 0.85, tall));
    CloudExtent extent;
    extent.bottom =
        max(BaseLift * high + (billows.y - 0.5) * BaseWaver, 0.0) * (1.0 - 0.75 * overcast) * (1.0 - height);
    extent.top = extent.bottom + height;
    return extent;
}

// The highest a cloud's top can be where the weather leaves this local coverage, as a share of the layer's thickness,
// so rays need not look above it.
float GetCloudCeiling(float local) {
    const float height = min(max(0.15, 1.15 * lerp(0.35, 1.0, GetCloudGrowth(local))), 1.0);
    const float lift = BaseLift + BaseWaver * 0.5;
    return lift + (1.0 - lift) * height;
}

// The clouds' density seen as a layer: their column, with the thin outer parts carved into rounded lumps by the
// billows, or frayed into wisps for soft clouds; an overcast sky keeps them whole.
float GetDensity(float column, float4 detail, float coverage, float softness) {
    const float carving = lerp(detail.g, detail.b, softness * softness);
    const float erosion = (1.0 - carving) * ErosionDepth * (1.0 - pow(coverage, 4.0));
    return saturate((column - erosion) / (1.0 - erosion));
}

#endif
