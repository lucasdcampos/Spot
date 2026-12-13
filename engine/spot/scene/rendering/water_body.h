#pragma once

#include "spot/core/math/vector.h"
#include "spot/render/water_ripples.h"
#include "spot/render/water_surface.h"
#include "spot/render/water_waves.h"
#include "spot/scene/component.h"

#include <memory>

namespace Spot {

// A body of water: a sea, a lake or a pond, drawn with waves, reflections, refraction, foam and everything under its
// surface, over what the scene drew. Its surface is the unit square on its entity's XZ plane that the entity's scale
// stretches, as BuiltInAssets::PlaneMesh draws it, at the entity's height, and turned about Y as the entity is.
// DrawScene() draws it with a WaterSurface, whose levels of detail keep it cheap however large it is; it has no
// collider, so what a game wants to float, wade or splash in it follows GetHeight() and Covers().
//
// The look is a WaterLook: WaterLook::Sea() and Lake() are the two the engine is tuned for. Wind, wave height and
// length make the waves; absorption and scatter color make the water's own color, which follows the light; foam,
// caustics and refraction are on top.
//
// Things stir the water through Disturb(), Wake(), AddFoam() and Splash(): its ripples are simulated, so rings spread,
// meet and fade and foam lingers, around the main camera (a fine grid up close and a wide one beyond it). A game calls
// them from where its things touch the water, as feet, shots, rotors and hulls do.
class WaterBody final : public Component {
public:
    WaterLook look = WaterLook::Lake();
    // Meters across the cells of the finest triangles, and how far, in patches, each level of detail reaches; see
    // WaterDesc.
    float cellSize = 0.5f;
    float detailDistance = 2.5f;
    // Whether things stir the water, and how strongly the simulated ripples tilt it and whiten it, against their size.
    bool stirring = true;
    float stirringStrength = 1.0f;

    // Whether the point, along X and Z, is over the water.
    bool Covers(Vector3 position) const;
    // The height of the surface in the world above the point, with its waves and ripples, as drawn; the entity's height
    // for points the water does not cover.
    float GetHeight(Vector3 position) const;
    // The unit normal of the surface there.
    Vector3 GetNormal(Vector3 position) const;
    // How far under the surface the point is: the surface's height less its own, 0 or less when it is above it.
    float GetDepthAt(Vector3 position) const { return GetHeight(position) - position.y; }
    // How white the water is where the simulation has foam, from 0 to 1.
    float GetFoam(Vector3 position) const;

    // Pushes the surface down at the point by amount meters (up when negative), most at its middle and none at radius:
    // a ring spreads from it. A foot is 0.02 meters over 0.15, a shot 0.04 over 0.1, a rock thrown in a few centimeters
    // over a few tenths. Points outside the grids around the camera do nothing.
    void Disturb(Vector3 position, float radius, float amount);
    // Does that along the way from one point to another, as a body wading or a boat moving does.
    void Wake(Vector3 from, Vector3 to, float radius, float amount);
    // Whitens the surface at the point, from 0 to 1.
    void AddFoam(Vector3 position, float radius, float amount);
    // A thing falling in: rings spreading and foam, as hard as strength, 1 for what a crate thrown in from a few meters
    // makes and 0.25 for a shot, and wider for larger things (the radius, in meters).
    // foam scales how white it makes the water, from 0 for none to 1 as a sea; a pond is stirred without it.
    void Splash(Vector3 position, float strength, float radius = 0.0f, float foam = 1.0f);

    // The surface drawing it, made again when its placement or size changed.
    WaterSurface* GetSurface();
    // The seconds its waves are at.
    double GetTime() const { return m_time; }
    // The simulations of what stirs it, null until they are made (as the scene starts).
    WaterRipples* GetNearRipples() const { return m_near.get(); }
    WaterRipples* GetWideRipples() const { return m_wide.get(); }

protected:
    void OnStart() override;
    void OnUpdate(float deltaTime) override;
    void Serialize(Archive& archive) override;

private:
    void MakeRipples();
    // The rectangle that the entity's transform puts the water in.
    WaterDesc GetPlacement() const;

    std::shared_ptr<WaterSurface> m_surface;
    // The waves of the look, which questions of the surface are answered with.
    mutable WaterWaves m_waves;
    std::shared_ptr<WaterRipples> m_near;
    std::shared_ptr<WaterRipples> m_wide;
    double m_time = 0.0;
};

} // namespace Spot
