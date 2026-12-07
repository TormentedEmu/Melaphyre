# Shader Showcase

A small sample of Melaphyre's open materials (Docs/Design/Materials.md): an **unlit** material and three
**surface shaders** written in HLSL under `Assets/Shaders/`:

| Object | Material | What it shows |
|--------|----------|---------------|
| Unlit Cube | `Unlit.mat` | the Unlit shading model: the base colour as it is, no lighting |
| Dissolve Sphere | `Dissolve.mat` + `Dissolve.hlsl` | procedural noise drives the alpha of a masked, metallic surface; a glowing edge; the shadow and depth passes dissolve too |
| Toon Torus | `Toon.mat` + `Toon.hlsl` | an Unlit material that lights itself: banded diffuse from the main light, a rim |
| Hologram Capsule | `Hologram.mat` + `Hologram.hlsl` | Unlit and blended: scrolling scan lines, a fresnel glow, flicker |

Every texture is procedural (no third-party assets). Change the shaders while the editor is open: they
recompile and every material updates in place. The parameters (`#pragma property`) appear in the
materials' Inspector, in `material.get`, and in Lua (`material:GetParameter("Progress")`,
`renderer:SetMaterialParameter("Progress", 0.8)`).

Run it: open the project in the editor and press Play, or

```sh
Melaphyre-Runtime --project Projects/ShaderShowcase/ShaderShowcase.mproj
```

Self-test (the "Sample games" suite of `Scripts/test.py` and CTest):

```sh
Melaphyre-Runtime --project Projects/ShaderShowcase/ShaderShowcase.mproj --test --headless --scene Assets/Scenes/SelfTest.scene
```

![The showcase](Screenshots/Showcase_1280x720.png)
