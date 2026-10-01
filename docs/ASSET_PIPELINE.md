# Unified Asset Cooker & Pipeline

All asset baking and packaging is handled by the unified **`AssetCooker`** binary (`build/bin/AssetCooker.exe`).
There is no longer any need for external scripts.

```
assets/
├── audio/          (Sound effects & voice: .mp3, .wav)
├── fonts/          (Typography: .ttf)
├── ui/             (RmlUi templates & styles: .rml, .rcss)
├── shaders/        (Source shader definitions: .sc, varying.def.sc)
├── maps/           (Raw GLB maps: new_dust2.glb)
├── models/         (Raw GLB models: guns/*.glb, characters/*.glb)
│
└── baked/          <-- AUTO-GENERATED RUNTIME BINARIES
    ├── maps/       (new_dust2.bin + textures/new_dust2/*.dds)
    ├── models/     (guns/*.tmdl, characters/*_body.tmdl, character.thit)
    └── shaders/    (dx11/*.bin, spirv/*.bin)
```

---

## ⚡ 1-Click Cook & Pack (Single Binary)
```powershell
build\bin\AssetCooker.exe [output_pak_path]
```
*(Default destination: `build/bin/paks/base.pak`)*

What `AssetCooker` does automatically:
1. **Syncs Authored Static Assets** (`audio/`, `fonts/`, `ui/`) to `assets/baked/`.
2. **Scans & Bakes 3D Models** (`assets/models/*.glb` -> `assets/baked/models/*.tmdl`, `*.thit`).
3. **Scans & Bakes Maps** (`assets/maps/*.glb` -> `assets/baked/maps/*.bin` + BC1/BC3 textures).
4. **Packs the `.pak` Archive** with clean progress bar and summary statistics.
