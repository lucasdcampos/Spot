// The water's surface, drawn over the opaque scene it reads. What reaches the eye is three things: the sky and the lights
// reflected by the waves (more of it the lower the view), what is seen through the water, bent by the waves, dimmed and
// tinted by every meter it goes through, and the light the water itself scatters back, which is all there is where it
// is too deep to see the bottom; and foam over them. The waves are the vertex shader's larger ones, which gather
// crests, and the ripples added here down to what a pixel can resolve, with those the ripple grids hold.
#include "water_common.hlsl"

struct Input {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
    float4 detail : TEXCOORD1;
    float2 extra : TEXCOORD2;
};

// The perceptual roughness of the smoothest water, which the waves' own tilt adds to.
static const float WaterBaseAlpha = 0.012;

float3 SampleSky(float3 direction, float roughness) {
    return skyReflections.SampleLevel(skyReflectionsSampler, direction, roughness * skyLighting.y).rgb;
}

// The screen's UV of a world position.
float2 ProjectToScreen(float3 position) {
    const float4 clip = mul(waterViewProjection, float4(position, 1.0));
    return float2(clip.x, -clip.y) / max(clip.w, 1e-4) * 0.5 + 0.5;
}

float4 main(Input input) : SV_Target0 {
    const float3 position = input.worldPosition;
    const float2 pixel = input.position.xy;
    const float time = waterTimes.x;
    const float3 toCamera = cameraPosition.xyz - position;
    const float viewDistance = length(toCamera);
    const float3 toViewer = toCamera / max(viewDistance, 1e-4);
    const float2 rest = input.detail.xy;
    const float2 relative = rest - waterOrigin.xy;
    const float2 restX = ddx(rest);
    const float2 restY = ddy(rest);
    const float footprint = max(max(length(restX), length(restY)), 1e-3);
    const bool below = cameraPosition.y < position.y;

    // Wind gusts: patches of ripples among calmer water, drifting downwind.
    const float4 gustNoise =
        WATER_NOISE.SampleLevel(WATER_NOISE_SAMPLER, rest * 0.045 + waterOrigin.zw * (time * 0.8) * 0.045, 0.0);
    const float gust = 0.45 + 1.1 * gustNoise.r;

    // The ripples a pixel can resolve tilt the surface; the others, with those the cells could not show, roughen it.
    float2 slope = input.detail.zw;
    float lost = input.extra.y;
    float2 ripple = 0.0;
    [loop] for (int i = 0; i < WATER_RIPPLES; ++i) {
        const float4 a = rippleA[i];
        const float waveLength = 6.2831853 / a.z;
        const float resolved = saturate((waveLength / footprint - 2.0) * 0.5);
        const float ak = a.w * a.z;
        lost += ak * ak * (1.0 - resolved * resolved) * 0.5;
        if (resolved > 0.0) {
            ripple += a.xy * (ak * resolved * cos(a.z * dot(a.xy, relative) + rippleB[i].x));
        }
    }
    // Detail seen along the surface, far or low, is small steep slopes that reflect the sky in specks and flicker as the
    // view moves, so it fades out with the angle the water is seen at.
    const float detailShare = lerp(0.3, 1.0, saturate(toViewer.y * 3.5));
    slope += ripple * (gust * waterTimes.y * detailShare);
    // What things stir: rings around feet, shots and rotors, from the near grid and the wide one.
    const float4 nearRipple = SampleWaterRipples(WATER_NEAR_RIPPLES, WATER_NEAR_RIPPLES_SAMPLER, nearGrid, position.xz);
    const float4 wideRipple = SampleWaterRipples(WATER_FAR_RIPPLES, WATER_FAR_RIPPLES_SAMPLER, farGrid, position.xz);
    slope += (nearRipple.zw * gridGains.x + wideRipple.zw * gridGains.y) * lerp(0.5, 1.0, detailShare);
    const float stirredFoam = saturate(max(nearRipple.y, wideRipple.y) * gridGains.z);

    const float3 geometric = normalize(float3(-input.detail.z, 1.0, -input.detail.w));
    const float3 normal = normalize(float3(-slope.x, 1.0, -slope.y));
    const float alpha = sqrt(WaterBaseAlpha * WaterBaseAlpha + lost);
    const float roughness = clamp(sqrt(alpha), 0.05, 1.0);

    const float depthHere = input.position.z;
    const int2 pixelAt = int2(pixel);
    const float sceneDepth = GetWaterSceneDepth(pixelAt);
    const bool hasScene = sceneDepth < 0.99999;
    float3 scenePosition = position;
    float path = 400.0;
    float vertical = 400.0;
    if (hasScene) {
        scenePosition = GetWaterPosition(pixel, sceneDepth);
        path = length(scenePosition - position);
        vertical = position.y - scenePosition.y;
    }
    const float3 absorption = waterAbsorption.rgb;
    const float murk = waterAbsorption.w;

    if (below) {
        // From under the surface, it is a window onto the sky, a circle around straight up, and a mirror of the water
        // beyond it, which holds nothing but the water's own light.
        const float3 incident = -toViewer;
        const float3 refracted = refract(incident, -normal, 1.33);
        const float3 body = waterScatter.rgb * GetWaterBodyLight(position, pixel);
        const float3 nearFog = exp(-(absorption + murk) * viewDistance);
        float3 color = body * (1.0 - nearFog);
        if (dot(refracted, refracted) > 0.0) {
            const float cosine = saturate(dot(toViewer, -normal));
            const float fresnel = WaterReflectance + (1.0 - WaterReflectance) * pow(1.0 - cosine, 5.0);
            color += SampleSky(refracted, roughness * 0.5) * exp(-absorption * viewDistance) * (1.0 - fresnel);
            color += body * fresnel * nearFog;
        } else {
            color += body * nearFog;
        }
        return float4(ApplyFog(color, position - fogCamera.xyz), 1.0);
    }

    SurfacePoint surface;
    surface.position = position;
    surface.normal = normal;
    surface.pixel = pixel;
    surface.doubleSided = false;
    surface.roughness = roughness;
    surface.reflectance = WaterReflectance;
    const SurfaceLight light = LightSurface(surface, 0.0, 0.0, 0.0, false);
    const float fresnel = light.environmentReflectance.x;

    // What is seen through the water is bent where it leaves it, by how the waves tilt it, toward the point the ray
    // reaches the bottom at; flat water bends it some already, and the pixels do not show that.
    const float2 uv = pixel / clusterDepth.zw;
    float2 seen = uv;
    if (hasScene && waterScatter.w > 0.0) {
        const float depthBelow = clamp(vertical, 0.0, 6.0);
        const float3 bent = refract(-toViewer, normal, 1.0 / 1.33);
        const float3 straight = refract(-toViewer, float3(0.0, 1.0, 0.0), 1.0 / 1.33);
        const float3 bentEnd = position + bent * (depthBelow / max(-bent.y, 0.1));
        const float3 flatEnd = position + straight * (depthBelow / max(-straight.y, 0.1));
        float2 shift = (ProjectToScreen(bentEnd) - ProjectToScreen(flatEnd)) * waterScatter.w;
        // Nothing moves by more than a few percent of the screen, and nothing that stands in front shows through.
        shift = clamp(shift, -0.04, 0.04);
        const float2 candidate = clamp(uv + shift * saturate(vertical * 2.0), 0.002, 0.998);
        if (GetWaterSceneDepth(int2(candidate * clusterDepth.zw)) >= depthHere) {
            seen = candidate;
        }
    }
    const float blur = clamp(log2(1.0 + path * (murk * 6.0 + 0.04)), 0.0, 6.0);
    float3 bottom = WATER_SCENE_COLOR.SampleLevel(WATER_SCENE_COLOR_SAMPLER, seen, blur).rgb;
    const float3 here = WATER_SCENE_COLOR.Load(int3(pixelAt, 0)).rgb;

    const float sunHeight = lightCount.x > 0 ? max(-lights[0].directionAndRange.y, 0.12) : 1.0;
    const float sunLight = GetWaterSunLight(scenePosition);
    if (hasScene && waterSettings.z > 0.0 && sunLight > 0.0) {
        const float3 toSun = lightCount.x > 0 ? -lights[0].directionAndRange.xyz : float3(0.0, 1.0, 0.0);
        const float2 gathered = scenePosition.xz + toSun.xz / max(toSun.y, 0.2) * clamp(vertical, 0.0, 12.0);
        const float fade = exp(-clamp(vertical, 0.0, 30.0) * 0.28) * saturate(vertical * 3.0);
        bottom *= 1.0 + waterSettings.z * GetWaterCaustics(gathered) * sunLight * fade;
    }

    // Each color is lost along the ray down, and along the sun's light that lit the bottom.
    const float lightPath = max(vertical, 0.0) / sunHeight;
    const float3 transmitted = exp(-absorption * (min(path, 80.0) + lightPath));
    const float3 filled = 1.0 - exp(-(absorption + murk) * min(path, 60.0));
    const float3 scattered = waterScatter.rgb * (light.diffuse * 0.8 + light.surroundings * 1.2) * filled;
    // Light that passes through the thin top of a wave seen against the sun, which glows green in it.
    float3 translucency = 0.0;
    if (lightCount.x > 0 && gridGains.w > 0.001) {
        const float3 toSun = -lights[0].directionAndRange.xyz;
        const float crest = saturate((position.y - waterTimes.z) / (gridGains.w * 1.2) + 0.15);
        const float facing = pow(saturate(dot(-toViewer, toSun + normal * 0.25)), 3.0);
        translucency = float3(0.05, 0.34, 0.26) * lights[0].color.rgb * (crest * facing * GetCloudShadow(position, toSun) * 0.35);
    }
    const float3 through = bottom * transmitted + scattered + translucency;

    // Rays tilted under the horizon by the waves would reflect the water again, not black, so the occlusion is softened.
    const float reflection = lerp(1.0, GetReflectionOcclusion(surface, geometric, 1.0), 0.5);
    float3 reflected = light.reflectedSurroundings * light.environmentReflectance * reflection + light.highlights;

    // Foam: where crests fold, where waves run up the shore, and where things stir the water.
    const float whitecaps = saturate(waterSettings.x);
    const float breaking =
        saturate((lerp(0.35, 1.0, whitecaps) - input.extra.x) * 3.2) * step(0.001, whitecaps);
    const float4 foamA = WATER_NOISE.SampleLevel(WATER_NOISE_SAMPLER, rest * 0.55 + float2(0.03, 0.011) * time, 0.0);
    const float4 foamB = WATER_NOISE.SampleLevel(WATER_NOISE_SAMPLER, rest * 2.1 - float2(0.017, 0.02) * time, 0.0);
    const float bubbles = smoothstep(0.34, 0.62, foamA.g * 0.55 + foamB.g * 0.45 + foamA.a * 0.15);
    // Whitecaps far away are thin streaks that flicker as the view moves, so they fade out with distance.
    const float cresting = saturate(breaking * (0.55 + 0.8 * foamA.r)) * bubbles * (1.0 - smoothstep(300.0, 1500.0, viewDistance));
    const float swash = 0.3 * sin(time * 0.75 + foamA.r * 9.0) + 0.2 * (foamB.a - 0.5);
    const float shore = waterSettings.y * smoothstep(0.02, 0.14, vertical) * (1.0 - smoothstep(0.1, 0.85, vertical + swash)) *
                        smoothstep(0.22, 0.5, bubbles * 0.8 + foamA.r * 0.35) * step(vertical, 3.0);
    // Stirred foam breaks into bubbles and lanes, whiter the more of it there is.
    const float spent = smoothstep(0.3, 0.62, stirredFoam * (0.4 + 0.75 * (bubbles * 0.65 + 0.35 * foamA.r) + 0.35 * foamB.a));
    const float foam = saturate(max(cresting, max(shore, spent)));

    float3 color = through * (1.0 - fresnel) + reflected;
    // Foam takes light as a matte white surface does, and covers the water under it and its reflections.
    const float3 foamColor = float3(0.86, 0.9, 0.92) * (light.diffuse + light.surroundings * 1.1) * 0.9;
    color = lerp(color, foamColor, foam * 0.92);
    color = ApplyFog(color, position - fogCamera.xyz);

    // Against what it meets, the water fades out, so no line shows along the shore or around what stands in it; foam
    // is on top of that, drawn as the line the water breaks on.
    const float edge = hasScene ? saturate(vertical / max(waterSettings.w, 0.01)) : 1.0;
    const float3 foamFogged = ApplyFog(foamColor, position - fogCamera.xyz);
    float3 result = lerp(here, color, edge);
    result = lerp(result, foamFogged, foam * (1.0 - edge) * 0.92);
    return float4(result, 1.0);
}
