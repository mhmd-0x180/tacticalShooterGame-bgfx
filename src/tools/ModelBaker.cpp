// #include "core/GltfLoader.hpp"
// #include "core/ModelFormat.hpp"
// #include "core/Logger.hpp"

// #include <iostream>
// #include <filesystem>
// #include <string>
// #include <vector>
// #include <chrono>

// namespace fs = std::filesystem;

// static fs::path GetBakedPath(const fs::path& glbPath, const std::string& newExt) {
//     // If input is "assets/models/guns/ak12.glb", output is "assets/baked/models/guns/ak12.tmdl"
//     std::string relStr = glbPath.generic_string();
//     if (relStr.find("assets/models/") != std::string::npos) {
//         std::string sub = relStr.substr(relStr.find("assets/models/") + 14); // e.g. "guns/ak12.glb"
//         fs::path p = fs::path("assets") / "baked" / "models" / sub;
//         p.replace_extension(newExt);
//         fs::create_directories(p.parent_path());
//         return p;
//     }
//     // Fallback: assets/baked/models/<filename>
//     fs::path p = fs::path("assets") / "baked" / "models" / (glbPath.stem().string() + newExt);
//     fs::create_directories(p.parent_path());
//     return p;
// }

// void BakeModel(const fs::path& glbPath) {
//     const fs::path tmdlPath = GetBakedPath(glbPath, ".tmdl");
//     std::cout << "\n[ModelBaker] Processing Model: " << glbPath.string() << "\n";

//     core::LoadedModel model{};
//     const auto t0 = std::chrono::high_resolution_clock::now();
//     if (!core::LoadGlb(glbPath.string(), model)) {
//         std::cerr << "  [Error] Failed to parse GLB: " << glbPath << "\n";
//         return;
//     }

//     if (!core::SaveModelToBinary(tmdlPath.string(), model)) {
//         std::cerr << "  [Error] Failed to write binary model: " << tmdlPath << "\n";
//         return;
//     }
//     const auto t1 = std::chrono::high_resolution_clock::now();
//     const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

//     const uintmax_t sz = fs::file_size(tmdlPath);
//     std::cout << "  [Done] Saved -> " << tmdlPath.string()
//               << " (" << (sz / 1024.0) << " KB, " << model.renderChunks.size()
//               << " chunks, " << model.colIndices.size() / 3 << " col tris) in " << ms << " ms\n";
// }

// void BakeCharacter(const fs::path& glbPath) {
//     std::cout << "\n[ModelBaker] Processing Character: " << glbPath.string() << "\n";
//     const auto t0 = std::chrono::high_resolution_clock::now();

//     // 1. Bake Render Model (body and head split)
//     core::CharacterRenderModel renderModel{};
//     if (core::LoadCharacterRenderModel(glbPath.string(), renderModel)) {
//         const fs::path bodyPath = GetBakedPath(glbPath, "_body.tmdl");
//         const fs::path headPath = GetBakedPath(glbPath, "_head.tmdl");

//         if (core::SaveModelToBinary(bodyPath.string(), renderModel.bodyModel)) {
//             std::cout << "  [Done] Saved Body Model -> " << bodyPath.string()
//                       << " (" << (fs::file_size(bodyPath) / 1024.0) << " KB)\n";
//         } else {
//             std::cerr << "  [Error] Failed to save body model -> " << bodyPath << "\n";
//         }

//         if (renderModel.hasSeparateHead) {
//             if (core::SaveModelToBinary(headPath.string(), renderModel.headModel)) {
//                 std::cout << "  [Done] Saved Head Model -> " << headPath.string()
//                           << " (" << (fs::file_size(headPath) / 1024.0) << " KB)\n";
//             } else {
//                 std::cerr << "  [Error] Failed to save head model -> " << headPath << "\n";
//             }
//         }
//     }

//     // 2. Bake Hitbox Mesh Set
//     core::CharacterMeshSet meshSet{};
//     if (core::LoadCharacterMeshes(glbPath.string(), meshSet)) {
//         const fs::path thitPath = GetBakedPath(glbPath, ".thit");
//         if (core::SaveCharacterMeshesToBinary(thitPath.string(), meshSet)) {
//             std::cout << "  [Done] Saved Hitbox Cache -> " << thitPath.string()
//                       << " (" << (fs::file_size(thitPath) / 1024.0) << " KB, "
//                       << meshSet.parts.size() << " parts)\n";
//         } else {
//             std::cerr << "  [Error] Failed to save hitbox cache -> " << thitPath << "\n";
//         }
//     }

//     const auto t1 = std::chrono::high_resolution_clock::now();
//     const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
//     std::cout << "  [Done] Character baking completed in " << ms << " ms\n";
// }

// int main(int argc, char* argv[]) {
//     std::cout << "========================================================\n"
//               << "       TMDL Model Baker - Offline Asset Pipeline        \n"
//               << "========================================================\n";

//     if (argc < 2) {
//         std::cout << "Usage: ModelBaker <asset_directory_or_file>\n"
//                   << "Example: ModelBaker assets/models\n";
//         return 1;
//     }

//     const fs::path target(argv[1]);
//     if (!fs::exists(target)) {
//         std::cerr << "[Error] Target does not exist: " << target << "\n";
//         return 1;
//     }

//     std::vector<fs::path> glbFiles;
//     if (fs::is_directory(target)) {
//         for (const auto& entry : fs::recursive_directory_iterator(target)) {
//             if (entry.is_regular_file()) {
//                 const auto ext = entry.path().extension().string();
//                 if (ext == ".glb" || ext == ".GLB") {
//                     glbFiles.push_back(entry.path());
//                 }
//             }
//         }
//     } else {
//         glbFiles.push_back(target);
//     }

//     for (const auto& glb : glbFiles) {
//         const std::string filename = glb.filename().string();
//         if (filename.find("character") != std::string::npos) {
//             BakeCharacter(glb);
//         } else if (filename.find("new_dust2") == std::string::npos) {
//             // Weapon / Prop models
//             BakeModel(glb);
//         }
//     }

//     std::cout << "\n========================================================\n"
//               << " All Models Successfully Pre-Baked to Zero-Copy TMDL!  \n"
//               << "========================================================\n";
//     return 0;
// }
