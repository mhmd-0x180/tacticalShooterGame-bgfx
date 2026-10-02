// #include "core/vfs/PakTypes.hpp"

// #include <iostream>
// #include <fstream>
// #include <vector>
// #include <filesystem>
// #include <string>
// #include <algorithm>
// #include <cstring>
// #include <unordered_set>
// #include <cctype>

// namespace fs = std::filesystem;

// // Explicit allowlist of runtime asset extensions loaded by client/server engines
// static const std::unordered_set<std::string> RUNTIME_ASSET_EXTENSIONS = {
//     // Baked 3D Models & Hitboxes
//     ".tmdl", ".thit",
//     // Baked Maps & Precompiled BGFX Shaders
//     ".bin",
//     // Textures & Images
//     ".dds", ".png", ".jpg", ".jpeg",
//     // RmlUi UI Templates & Stylesheets
//     ".rml", ".rcss",
//     // Typography Fonts
//     ".ttf", ".otf",
//     // Audio Sound Effects & Voice
//     ".mp3", ".wav", ".ogg", ".flac",
//     // Configuration & Metadata
//     ".json", ".ini"
// };

// struct FileToPack {
//     fs::path diskPath;
//     std::string relativePath;
//     uint64_t pathHash{0};
//     uint64_t fileSize{0};
// };

// int main(int argc, char* argv[]) {
//     std::cout << "========================================================\n"
//               << "       TPAK Asset Archiver (Phase 2 VFS Monolith)       \n"
//               << "========================================================\n";

//     if (argc < 3) {
//         std::cerr << "Usage: PakTool <input_dir1> [input_dir2 ...] <output_pak_file>\n"
//                   << "Example: PakTool assets build/bin/paks/base.pak\n";
//         return 1;
//     }

//     const fs::path outputPak(argv[argc - 1]);
//     const int numInputDirs = argc - 2;

//     // Ensure output directory exists
//     if (outputPak.has_parent_path()) {
//         fs::create_directories(outputPak.parent_path());
//     }

//     // 1. Gather all files across all input directories
//     std::vector<FileToPack> files;
//     for (int d = 1; d <= numInputDirs; ++d) {
//         const fs::path inputDir(argv[d]);
//         if (!fs::exists(inputDir)) {
//             std::cerr << "[Warning] Input path does not exist: " << inputDir << "\n";
//             continue;
//         }

//         if (fs::is_directory(inputDir)) {
//             const std::string dirName = inputDir.filename().generic_string();
//             const bool isRootLike = (dirName == "assets" || dirName == "baked");

//             for (const auto& entry : fs::recursive_directory_iterator(inputDir)) {
//                 if (entry.is_regular_file()) {
//                     std::string ext = entry.path().extension().generic_string();
//                     for (char& c : ext) {
//                         c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
//                     }

//                     // Only pack valid runtime formats (skips .glb, .blend, .sc, .tmp, .bak, etc.)
//                     if (!RUNTIME_ASSET_EXTENSIONS.contains(ext)) {
//                         continue;
//                     }

//                     std::string relStr;
//                     if (isRootLike) {
//                         // Strip the "assets/" or "baked/" root so files are "models/...", "ui/...", etc.
//                         relStr = fs::relative(entry.path(), inputDir).generic_string();
//                     } else {
//                         relStr = dirName + "/" + fs::relative(entry.path(), inputDir).generic_string();
//                     }

//                     const uint64_t hash = core::vfs::HashPath(relStr);
//                     const uint64_t sz = static_cast<uint64_t>(entry.file_size());

//                     files.push_back({
//                         entry.path(),
//                         relStr,
//                         hash,
//                         sz
//                     });
//                 }
//             }
//         } else if (fs::is_regular_file(inputDir)) {
//             std::string relStr = inputDir.filename().generic_string();
//             const uint64_t hash = core::vfs::HashPath(relStr);
//             const uint64_t sz = static_cast<uint64_t>(fs::file_size(inputDir));
//             files.push_back({
//                 inputDir,
//                 relStr,
//                 hash,
//                 sz
//             });
//         }
//     }

//     // Sort files deterministically by hash for cache coherence
//     std::sort(files.begin(), files.end(), [](const FileToPack& a, const FileToPack& b) {
//         return a.pathHash < b.pathHash;
//     });

//     std::cout << "[PakTool] Collected " << files.size() << " files total across inputs.\n";

//     // 2. Open output archive
//     std::ofstream out(outputPak, std::ios::binary | std::ios::trunc);
//     if (!out.is_open()) {
//         std::cerr << "[Error] Failed to open output pak file: " << outputPak << "\n";
//         return 1;
//     }

//     // Write placeholder header
//     core::vfs::PakHeader header{};
//     header.magic = core::vfs::PAK_MAGIC;
//     header.version = core::vfs::PAK_VERSION;
//     header.entryCount = static_cast<uint64_t>(files.size());
//     header.tocOffset = 0; // Will update after data writes
//     out.write(reinterpret_cast<const char*>(&header), sizeof(header));

//     std::vector<core::vfs::PakEntry> entries;
//     entries.reserve(files.size());

//     std::vector<uint8_t> buffer;

//     // 3. Write file payloads with 64-byte alignment
//     uint64_t totalBytesWritten = 0;
//     const size_t totalFiles = files.size();

//     std::cout << "[PakTool] Packaging " << totalFiles << " assets...\n";

//     for (size_t i = 0; i < files.size(); ++i) {
//         const auto& f = files[i];

//         // Align stream to 64-byte boundary
//         uint64_t currentPos = static_cast<uint64_t>(out.tellp());
//         size_t padBytes = 0;
//         if (currentPos % core::vfs::PAK_ALIGNMENT != 0) {
//             padBytes = core::vfs::PAK_ALIGNMENT - (currentPos % core::vfs::PAK_ALIGNMENT);
//             const uint8_t zeroPadding[64]{};
//             out.write(reinterpret_cast<const char*>(zeroPadding), static_cast<std::streamsize>(padBytes));
//             currentPos += padBytes;
//         }

//         core::vfs::PakEntry entry{};
//         entry.pathHash = f.pathHash;
//         entry.byteOffset = currentPos;
//         entry.compressedSize = f.fileSize;
//         entry.uncompressedSize = f.fileSize;
//         entry.compression = static_cast<uint8_t>(core::vfs::CompressionType::None);

//         if (f.fileSize > 0) {
//             std::ifstream in(f.diskPath, std::ios::binary);
//             if (!in.is_open()) {
//                 std::cerr << "\n[Error] Failed to read source file: " << f.diskPath << "\n";
//                 return 1;
//             }
//             buffer.resize(static_cast<size_t>(f.fileSize));
//             in.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(f.fileSize));
//             out.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(f.fileSize));
//             totalBytesWritten += f.fileSize;
//         }

//         entries.push_back(entry);

//         const double percent = (static_cast<double>(i + 1) / static_cast<double>(totalFiles)) * 100.0;
//         const double sizeDouble = static_cast<double>(f.fileSize);
//         std::cout << "  [" << (i + 1) << "/" << totalFiles << " (" << std::fixed << std::setprecision(1) << percent << "%)] "
//                   << f.relativePath << " (" << (f.fileSize >= 1024 * 1024 ? (sizeDouble / (1024.0 * 1024.0)) : (sizeDouble / 1024.0))
//                   << (f.fileSize >= 1024 * 1024 ? " MB" : " KB") << ")\n";
//     }

//     // 4. Write Table of Contents (TOC)
//     uint64_t tocPos = static_cast<uint64_t>(out.tellp());
//     if (tocPos % core::vfs::PAK_ALIGNMENT != 0) {
//         size_t padBytes = core::vfs::PAK_ALIGNMENT - (tocPos % core::vfs::PAK_ALIGNMENT);
//         const uint8_t zeroPadding[64]{};
//         out.write(reinterpret_cast<const char*>(zeroPadding), static_cast<std::streamsize>(padBytes));
//         tocPos += padBytes;
//     }

//     header.tocOffset = tocPos;
//     out.write(reinterpret_cast<const char*>(entries.data()),
//               static_cast<std::streamsize>(entries.size() * sizeof(core::vfs::PakEntry)));

//     // 5. Seek to beginning and write finalized header
//     out.seekp(0, std::ios::beg);
//     out.write(reinterpret_cast<const char*>(&header), sizeof(header));
//     out.close();

//     const uintmax_t finalSize = fs::file_size(outputPak);
//     std::cout << "========================================================\n"
//               << "[Success] Packed " << files.size() << " assets into '" << outputPak.string() << "'\n"
//               << "[Success] Payload data: " << std::fixed << std::setprecision(2)
//               << (static_cast<double>(totalBytesWritten) / (1024.0 * 1024.0)) << " MB\n"
//               << "[Success] Archive size: " << std::fixed << std::setprecision(2)
//               << (static_cast<double>(finalSize) / (1024.0 * 1024.0)) << " MB ("
//               << (finalSize / 1024) << " KB)\n"
//               << "========================================================\n";

//     return 0;
// }
