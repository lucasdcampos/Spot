// The layer is lit by the uniforms alone, without the sky's light toward each direction.
#define SKY_WITHOUT_TABLES
#include "sky.hlsl"
#include "clouds.hlsl"

// The sky's low clouds as a layer, drawn over the view after its opaque surfaces, where the volume is not drawn. The
// same shapes as the volume's stand above the layer's altitude as columns between each cloud's underside and its top,
// as the volume's clouds rise, a heightfield each pixel's ray steps through, wherever the camera is: from below it
// meets the bases overhead and the sides of the clouds beside them, from above their tops. They are lit as the volume's
// are: the light reaches the point the viewer sees through the columns between it and the light, and is scattered
// toward the viewer through as much cloud as the view crosses. The shader gives the depth of that point, so what is
// nearer hides them, and they hide what is beyond, such as the ground seen from above.

// render/cloud_noise.h tells what each channel holds.
Texture2D<float4> cloudNoise : register(t0, space2);
SamplerState cloudSampler : register(s0, space2);

struct Input {
    float4 position : SV_Position;
    float4 direction : TEXCOORD0;
};

struct Output {
    float4 color : SV_Target0;
    float depth : SV_Depth;
};

// As the volume's (clouds_volume.frag.hlsl): how much light a meter of cloud at its densest takes, how much more the
// light's way through it dims it, and the share of sunlight scattered about the cloud field.
static const float Extinction = 0.06;
static const float LightExtinction = 1.6;
static const float BouncedSunlight = 0.08;
// The view never crosses more of a cloud than about this many clouds across, however slanted.
static const float MaxCrossing = 0.8;
#define LIGHT_SAMPLES 4
#define COLUMN_STEPS 8
// Within this many meters of the layer's altitude, a camera crossing it sees the layer fade out, as there is no inside
// to fly through.
static const float CrossingDistance = 30.0;

// The distance along the ray to where it meets the layer, or a negative number when it does not, or the ground comes
// first. The layer and the ground are spheres around the planet's center, under the camera, and the heights are
// above the ground: differences of heights stay exact where differences of radii would round to half a meter.
float GetLayerDistance(float height, float altitude, float mu) {
    const float b = (PlanetRadiusMeters + height) * mu;
    const float c = (height - altitude) * (2.0 * PlanetRadiusMeters + height + altitude);
    const float discriminant = b * b - c;
    if (discriminant < 0.0) {
        return -1.0;
    }
    const float root = sqrt(discriminant);
    if (c < 0.0) {
        // From below, rays leave the layer's sphere, unless they go down into the ground first.
        const float ground = height * (2.0 * PlanetRadiusMeters + height);
        if (mu < 0.0 && b * b >= ground) {
            return -1.0;
        }
        return mu >= 0.0 ? -c / (b + root) : -b + root;
    }
    // From above, only rays going down meet it, at the nearer of the two points.
    return mu < 0.0 ? c / (-b + root) : -1.0;
}

// How much finer than the billows the second octave of them is, and how far toward the light, in clouds, a billow is
// looked for that would shade the one the viewer sees, and how deep that shade is: the relief of a cloud's lumps.
static const float FineScale = 3.3;
static const float ReliefReach = 0.06;
static const float ReliefDepth = 7.0;

// How much of their height the volume's clouds fill before they round off, which the columns stand as tall as, and
// how far in from the edge of their shapes the volume's billows and swells carve them, which the columns start at.
static const float DomeHeight = 0.65;
static const float ColumnErosion = 0.25;
// How far in from their edge the wisps fray the columns.
static const float FrayDepth = 0.35;

// How dense the cloud standing at a point of the noise is, for the weather around it, and where its underside and its
// top are, in meters above the layer's altitude: a dome that rises from nothing at its edge, lumpy with billows, on a
// base of its own. Without a cloud there the top is at the bottom.
float GetColumn(float2 uv, inout CloudWeather weather, float level, bool lumpy, out float density,
                out float bottom) {
    float shape = GetCloudColumn(cloudNoise, cloudSampler, uv, weather, volume.w, level);
    bottom = 0.0;
    // An overcast sky is one sheet, as dense in its thin parts as nearly in its thick ones, as the volume's is.
    const float overcast = pow(weather.local, 4.0);
    // Fine wisps fray their edges, as the volume's billows do.
    if (shape > 0.0) {
        const float fray = cloudNoise.SampleLevel(cloudSampler, uv * DetailScale * FineScale + 0.37, level).b;
        shape = saturate(shape - (1.0 - fray) * FrayDepth * (1.0 - overcast) * (1.0 - shape));
    }
    const float erosion = ColumnErosion * (1.0 - overcast);
    density = saturate((shape - erosion) / (1.0 - erosion));
    density = shape > 0.0 ? lerp(density, 0.4 + 0.6 * density, overcast) : 0.0;
    if (density <= 0.0) {
        return 0.0;
    }
    const CloudExtent extent = GetCloudExtent(cloudNoise, cloudSampler, uv, density, weather, level, lumpy, false);
    bottom = extent.bottom * volume.x;
    return bottom + (extent.top - extent.bottom) * volume.x * DomeHeight * smoothstep(0.0, 0.5, density);
}

// How far, in meters, a height is inside the cloud between the bottom and the top: negative outside, so the first of a
// ray's points inside any is where it turns positive.
float GetMargin(float height, float bottom, float top) {
    return min(height - bottom, top - height);
}

// The billows, two octaves deep, so each lump of a cloud is lumpy too, and the wisps of soft ones.
float4 GetDetail(float2 uv, float2 dx, float2 dy) {
    const float4 coarse = cloudNoise.SampleGrad(cloudSampler, uv * DetailScale, dx * DetailScale, dy * DetailScale);
    const float scale = DetailScale * FineScale;
    const float4 fine = cloudNoise.SampleGrad(cloudSampler, uv * scale + 0.37, dx * scale, dy * scale);
    return lerp(coarse, fine, 0.35);
}

Output main(Input input) {
    Output output;
    const float3 direction = normalize(input.direction.xyz / input.direction.w);
    const float3 camera = view.xyz;
    const float base = view.w;
    const float size = cloudShape.w;
    const float coverage = cloudShape.x;
    // The ray meets the columns' slab through its base from below, through the top of the tallest clouds the weather
    // there makes from above them, and starts in it from among them.
    const bool below = camera.y < base;
    const float slabDistance = camera.y > base + volume.x
                                   ? GetLayerDistance(camera.y, base + volume.x, direction.y)
                                   : (below ? GetLayerDistance(camera.y, base, direction.y) : 0.0);
    CloudWeather weather =
        GetCloudWeather(cloudNoise, cloudSampler,
                        (camera.xz + direction.xz * max(slabDistance, 0.0) - cloudMotion.xy) / (size * cloudMotion.z),
                        coverage, volume.z, volume.w);
    const float tallest = GetCloudCeiling(weather.local) * volume.x;
    const bool above = !below && camera.y > base + tallest;
    const float distance = below ? GetLayerDistance(camera.y, base, direction.y)
                                 : (above ? GetLayerDistance(camera.y, base + tallest, direction.y) : 0.0);
    const float entryHeight = below ? 0.0 : (above ? tallest : camera.y - base);

    // Where the ray meets the slab, in clouds and in the noise's texture, whose derivatives are taken before any pixel
    // leaves, for every sample to filter by.
    const float2 position = (camera.xz + direction.xz * max(distance, 0.0) - cloudMotion.xy) / size;
    const float2 uv = position / cloudMotion.z;
    const float2 dx = ddx(uv);
    const float2 dy = ddy(uv);
    if (distance < 0.0 || (distance == 0.0 && below) || coverage <= 0.0 || weather.local <= 0.0) {
        discard;
    }
    // The clouds a pixel spans, which picks the noise's mip level.
    const float footprint = max(length(dx), length(dy)) * cloudMotion.z;
    const float level = log2(max(footprint * cloudMotion.w, 1.0));

    // Along the ray through the slab, up to a couple of clouds across, the first point inside a column: from below,
    // the base of the cloud overhead or the side of one beside it the ray rises past; from above, a top. Found between
    // the steps where the ray goes in, and looked up again there twice, so the steps do not show as bands.
    const float rayCos = (PlanetRadiusMeters + camera.y) * direction.y / (PlanetRadiusMeters + base + entryHeight) +
                         distance / (PlanetRadiusMeters + base + entryHeight);
    const float rise = sign(rayCos) * max(abs(rayCos), 1e-3);
    const float across = max(length(direction.xz), 1e-3);
    const float span = min(max(rise > 0.0 ? tallest - entryHeight : entryHeight, 0.0) / abs(rise), 2.5 * size / across);
    const float toNoise = 1.0 / (size * cloudMotion.z);
    float along = -1.0;
    float outsideAlong = 0.0;
    float outside = -1.0;
    for (int i = 0; i < COLUMN_STEPS; ++i) {
        const float step = span * i / (COLUMN_STEPS - 1);
        float stepColumn;
        float stepBottom;
        const float stepTop =
            GetColumn(uv + direction.xz * step * toNoise, weather, level, true, stepColumn, stepBottom);
        const float inside = GetMargin(entryHeight + rise * step, stepBottom, stepTop);
        if (inside > 0.0) {
            along = step;
            if (i > 0) {
                for (int k = 0; k < 2; ++k) {
                    const float between = lerp(outsideAlong, along, saturate(outside / (outside - inside)));
                    float betweenColumn;
                    float betweenBottom;
                    const float betweenTop = GetColumn(uv + direction.xz * between * toNoise, weather, level, true,
                                                       betweenColumn, betweenBottom);
                    const float betweenInside = GetMargin(entryHeight + rise * between, betweenBottom, betweenTop);
                    if (betweenInside > 0.0) {
                        along = between;
                    } else {
                        outsideAlong = between;
                        outside = betweenInside;
                    }
                }
            }
            break;
        }
        outside = inside;
        outsideAlong = step;
    }
    // Where a pixel spans much of a cloud, it shows their average instead, which does not shimmer.
    const float far = smoothstep(0.15, 0.6, footprint);
    if (along < 0.0 && far <= 0.0) {
        discard;
    }
    along = max(along, 0.0);
    float column;
    float seenBottom;
    const float2 seen = uv + direction.xz * along * toNoise;
    const float seenTop = GetColumn(seen, weather, level, true, column, seenBottom);
    const float seenHeight = clamp(entryHeight + rise * along, seenBottom, max(seenTop, seenBottom));
    const float4 detail = GetDetail(seen, dx, dy);
    const float density = GetDensity(column, detail, weather.local, cloudShape.z) * smoothstep(0.05, 0.4, column);

    // The cloud the view crosses from there, at a few points beyond it, so thin edges let the sky through and dense
    // middles do not; they move with the point, so they do not show as bands either.
    const float sigma = Extinction * cloudShape.y;
    const float reachInside =
        min(max(rise > 0.0 ? seenTop - seenHeight : seenHeight - seenBottom, 0.0) / abs(rise) + 50.0,
            MaxCrossing * size / across);
    float opticalDepth = 0.0;
    float previousShare = 0.0;
    for (int m = 1; m <= 3; ++m) {
        const float share = m * m / 9.0;
        const float beyond = along + reachInside * (previousShare + share) * 0.5;
        const float2 at = uv + direction.xz * beyond * toNoise;
        float atColumn;
        float atBottom;
        const float atTop = GetColumn(at, weather, level, false, atColumn, atBottom);
        const float inside = saturate(GetMargin(entryHeight + rise * beyond, atBottom, atTop) /
                                      max((atTop - atBottom) * 0.2, 30.0));
        const float4 atDetail = cloudNoise.SampleLevel(cloudSampler, at * DetailScale, level);
        const float atDensity =
            GetDensity(atColumn, atDetail, weather.local, cloudShape.z) * smoothstep(0.05, 0.4, atColumn);
        opticalDepth += sigma * atDensity * inside * reachInside * (share - previousShare);
        previousShare = share;
    }
    // The billows the view meets make the cloud thicker in some places than others.
    const float averageDepth = sigma * 0.35 * min(volume.x * 0.3 / abs(rise), MaxCrossing * size);
    // Their edges are thin: the first column the view meets lets the sky through where it is, and more as its billows
    // carve it, rather than ending at a line.
    const float rim = lerp(smoothstep(0.0, 0.45, density), 1.0, pow(weather.local, 4.0));
    const float opacity = lerp((1.0 - exp(-opticalDepth * lerp(0.6, 1.3, detail.g))) * rim,
                               weather.local * (1.0 - exp(-averageDepth)), far);
    if (opacity <= 0.001) {
        discard;
    }

    float3 toLight;
    const float3 light = GetCloudLight(toLight);
    const float cosAngle = dot(direction, toLight);

    // The light reaches the point the viewer sees through the columns toward it, in steps growing away from it:
    // through its own column under a high light, and through those beside it under a low one, so the sides of clouds
    // facing the light are lit and the others in their shade.
    const float reach = min(volume.x / max(toLight.y, 0.15), size * lerp(0.6, 1.5, saturate(toLight.y * 3.0)));
    float lightDepth = 0.0;
    float previous = 0.0;
    for (int j = 1; j <= LIGHT_SAMPLES; ++j) {
        const float farther = reach * (j * j) / (LIGHT_SAMPLES * LIGHT_SAMPLES);
        const float middle = (previous + farther) * 0.5;
        float neighbor;
        float neighborBottom;
        const float neighborTop =
            GetColumn(seen + toLight.xz * middle * toNoise, weather, level + 0.5, false, neighbor, neighborBottom);
        const float lifted = seenHeight + toLight.y * middle;
        // Inside the cloud while between its bottom and its top, fading over a third of it, not ending at a step.
        lightDepth += neighbor *
                      saturate(GetMargin(lifted, neighborBottom, neighborTop) /
                               max((neighborTop - neighborBottom) * 0.35, 1.0)) *
                      (farther - previous);
        previous = farther;
    }
    // A lump toward the light shades the one beside it, which shows the lumps in relief.
    const float sideways = max(length(toLight.xz), 1e-3);
    const float2 toward = toLight.xz / sideways * (ReliefReach / cloudMotion.z);
    const float4 shading = GetDetail(seen + toward, dx, dy);
    const float upper = seenTop > seenBottom ? saturate((seenHeight - seenBottom) / (seenTop - seenBottom)) : 0.5;
    const float relief = max(shading.g - detail.g, 0.0) * ReliefDepth * density * (1.0 - far) * lerp(1.0, 0.7, upper);
    // The billows over the point thin or thicken the cloud the light crosses to it, which mottles their bases, and a
    // little their sunlit sides.
    const float mottling = lerp(1.0, lerp(1.5, 0.55, detail.g), (1.0 - far) * lerp(1.0, 0.6, upper));
    lightDepth = lerp(lightDepth, reach * 0.3, far) * sigma * LightExtinction * mottling + relief;

    // Seen away from the light, the sunlit side darkens in its folds ("powder"), as in the volume.
    const float folds = 1.0 - exp(-2.0 * (lightDepth + sigma * density * 60.0));
    const float powder = lerp(1.0, folds, 0.6 * saturate(0.5 - 0.5 * cosAngle));
    // The sky lights their tops, and the ground, more faintly, their bases; sunlight scattered about the clouds adds to
    // it, so no side of a cloud by day is black.
    const float3 ground = groundColor.rgb * groundLight.rgb;
    const float3 ambient =
        lerp(ground, skylight.rgb, lerp(0.4, 1.0, upper)) * lerp(0.8, 1.0, upper) + light * BouncedSunlight;
    const float3 cloudLight = cloudColor.rgb * (light * GetScattering(lightDepth, cosAngle) * powder + ambient);

    const float seenDistance = distance + along;
    float3 color = Expose(cloudLight);
    color = ApplyFog(color, direction * seenDistance);
    // Far away they fade into the haze, which the sky behind them shows.
    const float haze = exp(-seenDistance * max(settings.y, 0.05) / HazeDistance);
    const float fade = saturate(abs(camera.y - base) / CrossingDistance);
    const float alpha = opacity * haze * fade;
    output.color = float4(Dither(color, input.position.xy) * alpha, alpha);
    const float4 clip = mul(viewProjection, float4(direction * seenDistance, 1.0));
    output.depth = saturate(clip.z / clip.w);
    return output;
}
