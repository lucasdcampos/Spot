# Realistic materials

Use base-color images imported as colors (`srgb: true`), and normal, occlusion and metallic-roughness images as data
(`srgb: false`). Roughness occupies green, metallic blue and occlusion red in an ORM image. Most wood, concrete,
asphalt and foliage have metallic zero; exposed metals use one. Their texture channels multiply the material's
factors, so a textured material normally keeps roughness at one.

For a normal-mapped surface, set `roughnessNormalImage` in the ORM image's import settings to the normal image's
relative path, for example `concrete_normal.png` when both images share a folder. Reimporting builds roughness mips
that retain the normal details lost at a distance, reducing unstable highlights. The images may have different
sizes. The importer uses ORM alpha for variance, tracks changes to the normal image, and preserves the result with
or without compression. Reserve this setting for ORM data; its original alpha is replaced. The usual
`keepAlphaCoverage` setting instead belongs on foliage base-color cutouts.

The standard mesh shader applies this filtering automatically to marked ORM textures, including projected and
transparent materials. The material's normal strength controls it along with the visible bump detail; zero disables
both. Imported models with ORM and normal maps get filtered mipmaps automatically. Existing ORM textures remain
compatible. Custom surface shaders can use `Texture::HasNormalVariance()` and
the shared `ShadeOpaqueSurface` overload that accepts mip variance.

For thin leaves, enable `doubleSided` and set `transmission` to a positive value such as 0.5. The diffuse light is
split between reflection and transmission; zero retains legacy double-sided shading. This is a thin-sheet model,
not glass refraction. Generated models can store it in material `extras.spot.transmission`.

For tree crowns and bushes built of many cards, set `crownOcclusion` (0.5 to 0.8): light from all around reaches the
middle of the mesh's bounds the least, as the leaves around it take it, so the crown darkens toward its heart and
reads as a mass of foliage rather than a cloud of flat cards. It needs the foliage in a mesh of its own, whose bounds
are the crown's. Generated models can store it in material `extras.spot.crownOcclusion`.

Use `clearcoat` for lacquered paint or wood and `clearcoatRoughness` for the coat's finish. The coat adds its own
untinted highlights and reflections while attenuating the base layer. Imported glTF models support the scalar
factors of `KHR_materials_clearcoat`; coat textures and a separate coat normal map are not yet imported. No duplicate
transparent shell is needed. The coat shares normal-variance filtering with the base material.

On world-projected terrain, `detailNormalScale` adds a finer sample of the existing normal map. `detailNormalSize`
sets its repeat size in meters; zero uses one quarter of `worldTextureSize`. Detail fades when it becomes too small
on screen and retains unresolved roughness variance. `macroVariation` adds stable large-scale albedo variation;
values around 0.2 to 0.35 reduce repetitive tiling without changing the texture's alpha.
