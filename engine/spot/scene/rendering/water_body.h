#pragma once

#include "spot/core/math/vector.h"
#include "spot/render/water_ripples.h"
#include "spot/render/water_surface.h"
#include "spot/render/water_waves.h"
#include "spot/scene/component.h"

#include <memory>

namespace Spot {

// Water plane on the entity's XZ plane (sized by scale, no collider) with waves and simulated ripples.
class WaterBody final : public Component {
public:
    WaterLook look = WaterLook::Lake();
    float cellSize = 0.5f;
    float detailDistance = 2.5f;
    bool stirring = true;
    float stirringStrength = 1.0f;

    bool Covers(Vector3 position) const;
    float GetHeight(Vector3 position) const;
    Vector3 GetNormal(Vector3 position) const;
    float GetDepthAt(Vector3 position) const { return GetHeight(position) - position.y; }
    float GetFoam(Vector3 position) const;

    // Pushes the surface down by amount meters (negative raises); ignored outside the active ripple grids.
    void Disturb(Vector3 position, float radius, float amount);
    void Wake(Vector3 from, Vector3 to, float radius, float amount);
    void AddFoam(Vector3 position, float radius, float amount);
    void Splash(Vector3 position, float strength, float radius = 0.0f, float foam = 1.0f);

    WaterSurface* GetSurface();
    double GetTime() const { return m_time; }
    WaterRipples* GetNearRipples() const { return m_near.get(); }
    WaterRipples* GetWideRipples() const { return m_wide.get(); }

protected:
    void OnStart() override;
    void OnUpdate(float deltaTime) override;
    void Serialize(Archive& archive) override;

private:
    void MakeRipples();
    WaterDesc GetPlacement() const;

    std::shared_ptr<WaterSurface> m_surface;
    mutable WaterWaves m_waves;
    std::shared_ptr<WaterRipples> m_near;
    std::shared_ptr<WaterRipples> m_wide;
    double m_time = 0.0;
};

} // namespace Spot
