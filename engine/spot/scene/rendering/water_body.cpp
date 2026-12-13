#include "spot/scene/rendering/water_body.h"

#include "spot/core/io/archive.h"
#include "spot/scene/entity.h"
#include "spot/scene/rendering/camera.h"
#include "spot/scene/scene.h"

#include <algorithm>
#include <cmath>

namespace Spot {

namespace {

// The ripples around the camera: a fine grid for what happens close, where a ripple is a few centimeters across, and a
// wide one for what spreads far, rotors' wash and explosions' rings.
constexpr WaterRipplesDesc NearRipples{
    .resolution = 256, .cellSize = 0.1f, .waveSpeed = 1.0f, .damping = 1.7f, .foamLife = 3.0f};
constexpr WaterRipplesDesc WideRipples{
    .resolution = 256, .cellSize = 0.5f, .waveSpeed = 2.4f, .damping = 0.9f, .foamLife = 5.0f};

Vector2 Flat(Vector3 position) {
    return {position.x, position.z};
}

} // namespace

WaterDesc WaterBody::GetPlacement() const {
    const Matrix4& matrix = GetEntity().GetTransform().GetWorldMatrix();
    const Vector2 x{matrix.columns[0].x, matrix.columns[0].z};
    const Vector2 z{matrix.columns[2].x, matrix.columns[2].z};
    const float width = Length(x);
    const float depth = Length(z);
    return {.position = GetEntity().GetTransform().GetWorldPosition(),
            .axisX = width > 1e-6f ? x / width : Vector2{1.0f, 0.0f},
            .axisZ = depth > 1e-6f ? z / depth : Vector2{0.0f, 1.0f},
            .size = {width, depth},
            .look = look,
            .cellSize = cellSize,
            .detailDistance = detailDistance};
}

WaterSurface* WaterBody::GetSurface() {
    const WaterDesc placement = GetPlacement();
    if (placement.size.x <= 0.0f || placement.size.y <= 0.0f) {
        m_surface.reset();
        return nullptr;
    }
    if (m_surface) {
        const WaterDesc& desc = m_surface->GetDesc();
        if (desc.position != placement.position || desc.axisX != placement.axisX || desc.axisZ != placement.axisZ ||
            desc.size != placement.size || desc.cellSize != placement.cellSize ||
            desc.detailDistance != placement.detailDistance) {
            m_surface.reset();
        }
    }
    if (!m_surface) {
        m_surface = std::make_shared<WaterSurface>(placement);
    }
    m_surface->SetLook(look);
    m_surface->SetTime(m_time);
    WaterStirring stir;
    if (stirring) {
        MakeRipples();
        stir = {.nearGrid = m_near,
                .wideGrid = m_wide,
                .nearGain = 1.6f * stirringStrength,
                .wideGain = 1.2f * stirringStrength,
                .foamGain = stirringStrength};
    }
    m_surface->SetStirring(stir);
    return m_surface.get();
}

void WaterBody::MakeRipples() {
    if (!m_near) {
        m_near = std::make_shared<WaterRipples>(NearRipples);
    }
    if (!m_wide) {
        m_wide = std::make_shared<WaterRipples>(WideRipples);
    }
}

void WaterBody::OnStart() {
    if (stirring) {
        MakeRipples();
    }
}

void WaterBody::OnUpdate(float deltaTime) {
    if (!std::isfinite(deltaTime) || deltaTime < 0.0f) {
        return;
    }
    m_time += static_cast<double>(deltaTime) * 1.0;
    if (m_surface) {
        m_surface->SetTime(m_time);
    }
    if (!stirring || !m_near) {
        return;
    }
    // The grids follow the camera, which is where things can be seen stirring the water.
    if (const Camera* camera = FindMainCamera(GetScene())) {
        const Vector3 at = camera->GetEntity().GetTransform().GetWorldPosition();
        m_near->Recenter(Flat(at));
        m_wide->Recenter(Flat(at));
    }
    m_near->Step(deltaTime);
    m_wide->Step(deltaTime);
}

bool WaterBody::Covers(Vector3 position) const {
    const WaterDesc placement = GetPlacement();
    const Vector2 offset = Flat(position) - Flat(placement.position);
    const float along = offset.x * placement.axisX.x + offset.y * placement.axisX.y;
    const float across = offset.x * placement.axisZ.x + offset.y * placement.axisZ.y;
    return std::abs(along) <= placement.size.x * 0.5f && std::abs(across) <= placement.size.y * 0.5f;
}

float WaterBody::GetHeight(Vector3 position) const {
    const float level = GetEntity().GetTransform().GetWorldPosition().y;
    if (!Covers(position)) {
        return level;
    }
    m_waves.Configure(look);
    float height = level + m_waves.GetHeight(Flat(position), m_time);
    if (stirring && m_near) {
        height += m_near->GetHeight(Flat(position)) * 1.0f;
        if (m_wide) {
            height += m_wide->GetHeight(Flat(position));
        }
    }
    return height;
}

Vector3 WaterBody::GetNormal(Vector3 position) const {
    if (!Covers(position)) {
        return {0.0f, 1.0f, 0.0f};
    }
    m_waves.Configure(look);
    Vector2 slope = m_waves.GetSlope(Flat(position), m_time);
    if (stirring && m_near) {
        slope = slope + m_near->GetSlope(Flat(position)) * (1.6f * stirringStrength);
        if (m_wide) {
            slope = slope + m_wide->GetSlope(Flat(position)) * (1.2f * stirringStrength);
        }
    }
    return Normalize(Vector3{-slope.x, 1.0f, -slope.y});
}

float WaterBody::GetFoam(Vector3 position) const {
    if (!stirring || !m_near) {
        return 0.0f;
    }
    return std::max(m_near->GetFoam(Flat(position)), m_wide ? m_wide->GetFoam(Flat(position)) : 0.0f);
}

void WaterBody::Disturb(Vector3 position, float radius, float amount) {
    if (!stirring || !IsActiveAndEnabled() || !Covers(position)) {
        return;
    }
    MakeRipples();
    m_near->Disturb(Flat(position), radius, amount);
    // The wide grid's cells are too coarse for a small thing's rings, which would only show as a smudge.
    if (radius >= WideRipples.cellSize * 0.4f) {
        m_wide->Disturb(Flat(position), radius, amount);
    }
}

void WaterBody::Wake(Vector3 from, Vector3 to, float radius, float amount) {
    if (!stirring || !IsActiveAndEnabled() || !Covers(to)) {
        return;
    }
    MakeRipples();
    m_near->Wake(Flat(from), Flat(to), radius, amount);
    if (radius >= WideRipples.cellSize * 0.4f) {
        m_wide->Wake(Flat(from), Flat(to), radius, amount);
    }
}

void WaterBody::AddFoam(Vector3 position, float radius, float amount) {
    if (!stirring || !IsActiveAndEnabled() || !Covers(position)) {
        return;
    }
    MakeRipples();
    m_near->AddFoam(Flat(position), radius, amount);
    if (radius >= WideRipples.cellSize * 0.4f) {
        m_wide->AddFoam(Flat(position), radius, amount);
    }
}

void WaterBody::Splash(Vector3 position, float strength, float radius, float foam) {
    if (!std::isfinite(strength) || strength <= 0.0f) {
        return;
    }
    strength = std::min(strength, 12.0f);
    // Bigger blows are wider, and sink the water deeper, with a bounded depth, a splash being water thrown out as much
    // as pushed down.
    const float width = radius > 0.0f ? radius : 0.12f + 0.22f * std::sqrt(strength);
    Disturb(position, width, -std::min(0.012f + 0.05f * strength, 0.45f));
    AddFoam(position, width * 1.1f, std::min(0.25f + 0.35f * strength, 1.0f) * std::max(foam, 0.0f));
}

void WaterBody::Serialize(Archive& archive) {
    archive.Field("absorption", look.absorption, {.tooltip = "How fast each color is lost per meter"});
    archive.Field("scatterColor", look.scatterColor,
                  {.tooltip = "The color the water's scattering gives back, as a share of the light reaching it"});
    archive.Field("murkiness", look.murkiness,
                  {.min = 0.0f, .max = 5.0f, .speed = 0.005f, .tooltip = "How cloudy it is, 0 for clear water"});
    archive.Field("waveHeight", look.waveHeight,
                  {.min = 0.0f, .max = 12.0f, .speed = 0.005f, .tooltip = "The significant wave height, in meters"});
    archive.Field("wavelength", look.wavelength,
                  {.min = 0.0f, .max = 500.0f, .speed = 0.1f, .tooltip = "The dominant waves' length; 0 for a sea's"});
    archive.Field("windDirection", look.windDirection,
                  {.min = -360.0f, .max = 360.0f, .speed = 0.5f, .tooltip = "Degrees from +X toward +Z the waves go"});
    archive.Field("directionSpread", look.directionSpread, {.min = 0.0f, .max = 2.0f, .speed = 0.01f});
    archive.Field("waveCenter", look.waveCenter, {.speed = 1.0f, .tooltip = "Where the waves go when they converge"});
    archive.Field(
        "waveStretch", look.waveStretch,
        {.min = 0.1f, .max = 10.0f, .speed = 0.01f, .tooltip = "How much wider along X than Z their crests are"});
    archive.Field("waveConvergence", look.waveConvergence,
                  {.min = 0.0f,
                   .max = 1.0f,
                   .speed = 1.0f,
                   .tooltip = "1 for waves that all go to the center, as round an island"});
    archive.Field("choppiness", look.choppiness,
                  {.min = 0.0f, .max = 3.0f, .speed = 0.01f, .tooltip = "How sharp the crests are"});
    archive.Field("rippleStrength", look.rippleStrength, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("waveSpeed", look.waveSpeed, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    archive.Field("seed", look.seed);
    archive.Field(
        "foam", look.foam,
        {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How much of the water is white with breaking waves"});
    archive.Field("shoreFoam", look.shoreFoam,
                  {.min = 0.0f, .max = 1.0f, .speed = 0.01f, .tooltip = "How much foam lines the shore"});
    archive.Field("refraction", look.refraction, {.min = 0.0f, .max = 3.0f, .speed = 0.01f});
    archive.Field("caustics", look.caustics, {.min = 0.0f, .max = 2.0f, .speed = 0.01f});
    archive.Field(
        "edgeSoftness", look.edgeSoftness,
        {.min = 0.01f, .max = 5.0f, .speed = 0.01f, .tooltip = "Meters it fades out over against what it meets"});
    archive.Field("cellSize", cellSize,
                  {.min = 0.05f, .max = 8.0f, .speed = 0.01f, .tooltip = "Meters across the finest triangles"});
    archive.Field("detailDistance", detailDistance, {.min = 1.0f, .max = 16.0f, .speed = 0.05f});
    archive.Field("stirring", stirring, {.tooltip = "Whether things stir it into rings and foam"});
    archive.Field("stirringStrength", stirringStrength, {.min = 0.0f, .max = 4.0f, .speed = 0.01f});
    if (archive.IsLoading()) {
        m_surface.reset();
    }
}

} // namespace Spot
