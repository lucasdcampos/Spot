// Everything seen from under the water: what the scene drew, dimmed and tinted by the water between it and the camera,
// and the water's own light where it is deeper than can be seen through. Drawn over the whole view before the
// surface is, which then shows the sky through its window; the sky and anything else is far, and gives the fog's color.
#include "water_common.hlsl"

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(Input input) : SV_Target0 {
    const float2 pixel = input.position.xy;
    const int2 at = int2(pixel);
    const float depth = GetWaterSceneDepth(at);
    const bool open = depth > 0.99999;
    const float3 scenePoint = GetWaterPosition(pixel, open ? 0.9999 : depth);
    const float distance = open ? 400.0 : length(scenePoint - cameraPosition.xyz);

    const float3 absorption = waterAbsorption.rgb;
    const float3 transmitted = exp(-absorption * min(distance, 80.0));
    const float3 filled = 1.0 - exp(-(absorption + waterAbsorption.w) * min(distance, 60.0));
    const float3 body = waterScatter.rgb * GetWaterBodyLight(cameraPosition.xyz, pixel);

    float3 color = body * filled;
    if (!open) {
        float3 scene = WATER_SCENE_COLOR.Load(int3(at, 0)).rgb;
        const float below = waterTimes.z - scenePoint.y;
        const float sunLight = GetWaterSunLight(scenePoint);
        if (waterSettings.z > 0.0 && below > 0.0 && sunLight > 0.0) {
            const float3 toSun = lightCount.x > 0 ? -lights[0].directionAndRange.xyz : float3(0.0, 1.0, 0.0);
            const float2 gathered = scenePoint.xz + toSun.xz / max(toSun.y, 0.2) * clamp(below, 0.0, 12.0);
            scene *= 1.0 + waterSettings.z * GetWaterCaustics(gathered) * sunLight * exp(-clamp(below, 0.0, 30.0) * 0.28) *
                               saturate(below * 3.0);
        }
        // The light that lit it came down through the water too.
        const float sunHeight = lightCount.x > 0 ? max(-lights[0].directionAndRange.y, 0.12) : 1.0;
        color += scene * transmitted * exp(-absorption * max(below, 0.0) / sunHeight);
    }
    return float4(color, 1.0);
}
