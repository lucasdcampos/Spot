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
