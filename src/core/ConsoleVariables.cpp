#include "core/ConsoleVariables.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>

namespace core {

// -----------------------------------------------------------------------------
// 1. Essential Tactical Engine CVars
// -----------------------------------------------------------------------------
REGISTER_CVAR(cl_drawhitboxes, false, CVAR_CHEAT, "Toggles rendering of OBB bone capsules");
REGISTER_CVAR(cl_showtelemetry, true, CVAR_ARCHIVE, "Toggles HUD performance, networking, and coordinate telemetry overlay");
REGISTER_CVAR(cl_shownetghost, false, CVAR_CHEAT, "Renders authoritative server position/capsule ghost wireframe");
REGISTER_CVAR(cl_shownettimeline, false, CVAR_ARCHIVE, "Renders real-time command/snapshot timeline bar on HUD");
REGISTER_CVAR(net_dumptick, true, CVAR_ARCHIVE, "Dumps a detailed trace log of state comparisons upon prediction mismatch");
REGISTER_CVAR(net_fakeping, 0.0f, CVAR_CHEAT, "Delays packet dispatch by N ms in debug builds");
REGISTER_CVAR(net_fakeloss, 0.0f, CVAR_CHEAT, "Drops X% of incoming/outgoing UDP packets");
REGISTER_CVAR(r_showCollision, false, CVAR_CHEAT, "Draws static map collision world wireframe geometry");
REGISTER_CVAR(r_drawbullettracer, true, CVAR_ARCHIVE, "Renders gun fire hitscan rays and tracers");
REGISTER_CVAR(r_drawbulletimpact, true, CVAR_ARCHIVE, "Renders bullet impact decals and markers where bullets hit");
REGISTER_CVAR(sv_cheats, false, CVAR_REPLICATED, "Enables cheat-protected cvars and commands");
REGISTER_CVAR(sv_airaccelerate, 12.0f, CVAR_ARCHIVE | CVAR_REPLICATED, "Air acceleration rate for air-strafing and trajectory steering (CS:GO default: 12.0)");
REGISTER_CVAR(sv_air_max_wishspeed, 0.75f, CVAR_ARCHIVE | CVAR_REPLICATED, "Maximum wish speed cap in air to prevent infinite speed gain while air strafing (CS:GO: 30 ups / ~0.75 m/s)");
REGISTER_CVAR(r_map_scale, 1.0f, CVAR_ARCHIVE, "Map unit scale multiplier (default 1.0 = native 1:1 metric glTF scale)");
REGISTER_CVAR(r_map_name, "", CVAR_ARCHIVE, "Specific map filename to load from assets/maps/ (empty = auto-load all)");
REGISTER_CVAR(cl_infinite_ammo, true, CVAR_NONE, "Enables infinite magazine and reserve ammo for weapons testing");
REGISTER_CVAR(r_api, "dx11", CVAR_ARCHIVE, "Graphics backend API: dx11, dx12, or vulkan");
REGISTER_CVAR(sensitivity, 1.0f, CVAR_ARCHIVE, "Mouse sensitivity multiplier [0.05 - 10.0]");
REGISTER_CVAR(m_yaw, 0.022f, CVAR_ARCHIVE, "Mouse yaw sensitivity scale factor in degrees/count (default: 0.022)");
REGISTER_CVAR(m_pitch, 0.022f, CVAR_ARCHIVE, "Mouse pitch sensitivity scale factor in degrees/count (default: 0.022)");
REGISTER_CVAR(volume_master, 1.0f, CVAR_ARCHIVE, "Master audio output volume [0.0 - 1.0]");
REGISTER_CVAR(volume_sfx, 1.0f, CVAR_ARCHIVE, "General sound effects volume [0.0 - 1.0]");
REGISTER_CVAR(volume_weapon, 1.0f, CVAR_ARCHIVE, "Weapon firing and reload sounds volume [0.0 - 1.0]");
REGISTER_CVAR(volume_footstep, 1.0f, CVAR_ARCHIVE, "Player and remote footsteps volume [0.0 - 1.0]");
REGISTER_CVAR(volume_ui, 1.0f, CVAR_ARCHIVE, "User interface and click sounds volume [0.0 - 1.0]");
REGISTER_CVAR(volume_ambient, 1.0f, CVAR_ARCHIVE, "Ambient environmental audio volume [0.0 - 1.0]");
REGISTER_CVAR(viewmodel_offset_x, 0.0f, CVAR_ARCHIVE, "Fine viewmodel X offset adjustment (positive right, negative left)");
REGISTER_CVAR(viewmodel_offset_y, 0.0f, CVAR_ARCHIVE, "Fine viewmodel Y offset adjustment (positive up, negative down)");
REGISTER_CVAR(viewmodel_offset_z, 0.0f, CVAR_ARCHIVE, "Fine viewmodel Z offset adjustment (positive forward, negative closer)");
REGISTER_CVAR(viewmodel_pitch, 0.0f, CVAR_ARCHIVE, "Fine viewmodel pitch angle adjustment in degrees");
REGISTER_CVAR(viewmodel_yaw, 0.0f, CVAR_ARCHIVE, "Fine viewmodel yaw angle adjustment in degrees");
REGISTER_CVAR(viewmodel_roll, 0.0f, CVAR_ARCHIVE, "Fine viewmodel roll angle adjustment in degrees");
REGISTER_CVAR(viewmodel_fov, 60.0f, CVAR_ARCHIVE, "First-person viewmodel field of view in degrees");

// -----------------------------------------------------------------------------
// 2. CVar Implementation
// -----------------------------------------------------------------------------
CVar::CVar(const char* name, bool defaultVal, uint32_t flags, const char* description) noexcept
    : m_flags(flags), m_type(CVarType::Bool), m_valBool(defaultVal), m_defaultBool(defaultVal)
{
    if (name) {
        std::strncpy(m_name, name, sizeof(m_name) - 1);
        m_nameHash = HashCVarName(m_name);
    }
    if (description) {
        std::strncpy(m_description, description, sizeof(m_description) - 1);
    }

    const char* str = defaultVal ? "1" : "0";
    std::strncpy(m_stringBuffers[0], str, sizeof(m_stringBuffers[0]) - 1);
    std::strncpy(m_stringBuffers[1], str, sizeof(m_stringBuffers[1]) - 1);
    std::strncpy(m_defaultString, str, sizeof(m_defaultString) - 1);

    CVarRegistry::Instance().RegisterCVar(this);
}

CVar::CVar(const char* name, int32_t defaultVal, uint32_t flags, const char* description) noexcept
    : m_flags(flags), m_type(CVarType::Int), m_valInt(defaultVal), m_defaultInt(defaultVal)
{
    if (name) {
        std::strncpy(m_name, name, sizeof(m_name) - 1);
        m_nameHash = HashCVarName(m_name);
    }
    if (description) {
        std::strncpy(m_description, description, sizeof(m_description) - 1);
    }

    const std::string str = std::format("{}", defaultVal);
    std::strncpy(m_stringBuffers[0], str.c_str(), sizeof(m_stringBuffers[0]) - 1);
    std::strncpy(m_stringBuffers[1], str.c_str(), sizeof(m_stringBuffers[1]) - 1);
    std::strncpy(m_defaultString, str.c_str(), sizeof(m_defaultString) - 1);

    CVarRegistry::Instance().RegisterCVar(this);
}

CVar::CVar(const char* name, float defaultVal, uint32_t flags, const char* description) noexcept
    : m_flags(flags), m_type(CVarType::Float), m_valFloat(defaultVal), m_defaultFloat(defaultVal)
{
    if (name) {
        std::strncpy(m_name, name, sizeof(m_name) - 1);
        m_nameHash = HashCVarName(m_name);
    }
    if (description) {
        std::strncpy(m_description, description, sizeof(m_description) - 1);
    }

    const std::string str = std::format("{:.4g}", defaultVal);
    std::strncpy(m_stringBuffers[0], str.c_str(), sizeof(m_stringBuffers[0]) - 1);
    std::strncpy(m_stringBuffers[1], str.c_str(), sizeof(m_stringBuffers[1]) - 1);
    std::strncpy(m_defaultString, str.c_str(), sizeof(m_defaultString) - 1);

    CVarRegistry::Instance().RegisterCVar(this);
}

CVar::CVar(const char* name, const char* defaultVal, uint32_t flags, const char* description) noexcept
    : m_flags(flags), m_type(CVarType::String)
{
    if (name) {
        std::strncpy(m_name, name, sizeof(m_name) - 1);
        m_nameHash = HashCVarName(m_name);
    }
    if (description) {
        std::strncpy(m_description, description, sizeof(m_description) - 1);
    }

    const char* str = defaultVal ? defaultVal : "";
    std::strncpy(m_stringBuffers[0], str, sizeof(m_stringBuffers[0]) - 1);
    std::strncpy(m_stringBuffers[1], str, sizeof(m_stringBuffers[1]) - 1);
    std::strncpy(m_defaultString, str, sizeof(m_defaultString) - 1);

    CVarRegistry::Instance().RegisterCVar(this);
}

bool CVar::SetBool(bool val, bool fromReplication) noexcept {
    if (IsCheat() && !fromReplication && !CVarRegistry::Instance().AreCheatsAllowed()) {
        LOG_WARN(::core::LogCategory::Console, "CVar '{}' is cheat-protected! Set 'sv_cheats 1' to modify.", m_name);
        return false;
    }

    const bool oldVal = m_valBool.load(std::memory_order_relaxed);
    if (oldVal == val && m_stringBuffers[m_activeStringIdx.load(std::memory_order_relaxed)][0] != '\0') {
        return true;
    }

    const uint32_t nextIdx = 1u - m_activeStringIdx.load(std::memory_order_relaxed);
    const char* strVal = val ? "1" : "0";
    std::strncpy(m_stringBuffers[nextIdx], strVal, sizeof(m_stringBuffers[nextIdx]) - 1);
    m_stringBuffers[nextIdx][sizeof(m_stringBuffers[nextIdx]) - 1] = '\0';

    m_valBool.store(val, std::memory_order_release);
    m_activeStringIdx.store(nextIdx, std::memory_order_release);

    LOG_INFO(::core::LogCategory::Console, "cvar: {} -> {}", m_name, strVal);

    if (IsReplicated() && !fromReplication) {
        ReplicatedCvarChange change{};
        change.nameHash = m_nameHash;
        std::snprintf(change.name, sizeof(change.name), "%s", m_name);
        std::strncpy(change.stringValue, strVal, sizeof(change.stringValue) - 1);
        change.type = CVarType::Bool;
        change.value.boolVal = val;
        CVarRegistry::Instance().QueueReplication(change);
    }

    return true;
}

bool CVar::SetInt(int32_t val, bool fromReplication) noexcept {
    if (IsCheat() && !fromReplication && !CVarRegistry::Instance().AreCheatsAllowed()) {
        LOG_WARN(::core::LogCategory::Console, "CVar '{}' is cheat-protected! Set 'sv_cheats 1' to modify.", m_name);
        return false;
    }

    const uint32_t nextIdx = 1u - m_activeStringIdx.load(std::memory_order_relaxed);
    const std::string strVal = std::format("{}", val);
    std::strncpy(m_stringBuffers[nextIdx], strVal.c_str(), sizeof(m_stringBuffers[nextIdx]) - 1);
    m_stringBuffers[nextIdx][sizeof(m_stringBuffers[nextIdx]) - 1] = '\0';

    m_valInt.store(val, std::memory_order_release);
    m_activeStringIdx.store(nextIdx, std::memory_order_release);

    LOG_INFO(::core::LogCategory::Console, "cvar: {} -> {}", m_name, strVal);

    if (IsReplicated() && !fromReplication) {
        ReplicatedCvarChange change{};
        change.nameHash = m_nameHash;
        std::snprintf(change.name, sizeof(change.name), "%s", m_name);
        std::strncpy(change.stringValue, strVal.c_str(), sizeof(change.stringValue) - 1);
        change.type = CVarType::Int;
        change.value.intVal = val;
        CVarRegistry::Instance().QueueReplication(change);
    }

    return true;
}

bool CVar::SetFloat(float val, bool fromReplication) noexcept {
    if (IsCheat() && !fromReplication && !CVarRegistry::Instance().AreCheatsAllowed()) {
        LOG_WARN(::core::LogCategory::Console, "CVar '{}' is cheat-protected! Set 'sv_cheats 1' to modify.", m_name);
        return false;
    }

    const uint32_t nextIdx = 1u - m_activeStringIdx.load(std::memory_order_relaxed);
    const std::string strVal = std::format("{:.4g}", val);
    std::strncpy(m_stringBuffers[nextIdx], strVal.c_str(), sizeof(m_stringBuffers[nextIdx]) - 1);
    m_stringBuffers[nextIdx][sizeof(m_stringBuffers[nextIdx]) - 1] = '\0';

    m_valFloat.store(val, std::memory_order_release);
    m_activeStringIdx.store(nextIdx, std::memory_order_release);

    LOG_INFO(::core::LogCategory::Console, "cvar: {} -> {}", m_name, strVal);

    if (IsReplicated() && !fromReplication) {
        ReplicatedCvarChange change{};
        change.nameHash = m_nameHash;
        std::snprintf(change.name, sizeof(change.name), "%s", m_name);
        std::strncpy(change.stringValue, strVal.c_str(), sizeof(change.stringValue) - 1);
        change.type = CVarType::Float;
        change.value.floatVal = val;
        CVarRegistry::Instance().QueueReplication(change);
    }

    return true;
}

bool CVar::SetString(std::string_view val, bool fromReplication) noexcept {
    if (IsCheat() && !fromReplication && !CVarRegistry::Instance().AreCheatsAllowed()) {
        LOG_WARN(::core::LogCategory::Console, "CVar '{}' is cheat-protected! Set 'sv_cheats 1' to modify.", m_name);
        return false;
    }

    const uint32_t nextIdx = 1u - m_activeStringIdx.load(std::memory_order_relaxed);
    const size_t copyLen = std::min(val.size(), sizeof(m_stringBuffers[nextIdx]) - 1);
    std::memcpy(m_stringBuffers[nextIdx], val.data(), copyLen);
    m_stringBuffers[nextIdx][copyLen] = '\0';

    m_activeStringIdx.store(nextIdx, std::memory_order_release);

    LOG_INFO(::core::LogCategory::Console, "cvar: {} -> \"{}\"", m_name, m_stringBuffers[nextIdx]);

    if (IsReplicated() && !fromReplication) {
        ReplicatedCvarChange change{};
        change.nameHash = m_nameHash;
        std::snprintf(change.name, sizeof(change.name), "%s", m_name);
        std::strncpy(change.stringValue, m_stringBuffers[nextIdx], sizeof(change.stringValue) - 1);
        change.type = CVarType::String;
        CVarRegistry::Instance().QueueReplication(change);
    }

    return true;
}

bool CVar::SetFromString(std::string_view val, bool fromReplication) noexcept {
    while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.remove_prefix(1);
    while (!val.empty() && (val.back() == ' ' || val.back() == '\t')) val.remove_suffix(1);

    switch (m_type) {
        case CVarType::Bool: {
            if (val == "1" || val == "true" || val == "True" || val == "TRUE" ||
                val == "yes" || val == "Yes" || val == "on" || val == "ON") {
                return SetBool(true, fromReplication);
            }
            if (val == "0" || val == "false" || val == "False" || val == "FALSE" ||
                val == "no" || val == "No" || val == "off" || val == "OFF") {
                return SetBool(false, fromReplication);
            }
            int parsed = 0;
            const auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), parsed);
            if (ec == std::errc()) {
                return SetBool(parsed != 0, fromReplication);
            }
            return false;
        }
        case CVarType::Int: {
            int32_t parsed = 0;
            const auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), parsed);
            if (ec == std::errc()) {
                return SetInt(parsed, fromReplication);
            }
            return false;
        }
        case CVarType::Float: {
            char temp[64]{};
            const size_t copyLen = std::min(val.size(), sizeof(temp) - 1);
            std::memcpy(temp, val.data(), copyLen);
            temp[copyLen] = '\0';
            char* end = nullptr;
            const float parsed = std::strtof(temp, &end);
            if (end != temp) {
                return SetFloat(parsed, fromReplication);
            }
            return false;
        }
        case CVarType::String: {
            return SetString(val, fromReplication);
        }
    }
    return false;
}

void CVar::ResetToDefault() noexcept {
    SetFromString(m_defaultString, false);
}

// -----------------------------------------------------------------------------
// 3. CVarRegistry Implementation
// -----------------------------------------------------------------------------
CVarRegistry& CVarRegistry::Instance() noexcept {
    static CVarRegistry s_instance;
    return s_instance;
}

CVarRegistry::CVarRegistry() noexcept {
    // Built-in console utility commands
    RegisterCommand("help", [](const CommandArgs& args) {
        (void)args;
        LOG_INFO(::core::LogCategory::Console, "--- Registered Console Commands & CVars ---");
        CVarRegistry::Instance().ForEachCVar([](const CVar& cvar) {
            LOG_INFO(
                ::core::LogCategory::Console,
                "  {:24} = \"{}\" [{}]",
                cvar.GetName(),
                cvar.GetStringView(),
                cvar.GetDescription()
            );
        });
    }, "Lists all registered console variables and commands");

    RegisterCommand("cvarlist", [](const CommandArgs& args) {
        CVarRegistry::Instance().ExecuteCommand("help");
        (void)args;
    }, "Alias for 'help'");

    RegisterCommand("exec", [](const CommandArgs& args) {
        if (args.ArgC() > 1) {
            CVarRegistry::Instance().ExecuteConfigFile(args[1]);
        } else {
            LOG_WARN(::core::LogCategory::Console, "Usage: exec <filename.cfg>");
        }
    }, "Executes console commands and CVar definitions from a config file");

    RegisterCommand("writeconfig", [](const CommandArgs& args) {
        const std::string_view targetFile = (args.ArgC() > 1) ? args[1] : "config.cfg";
        CVarRegistry::Instance().SaveConfigFile(targetFile);
    }, "Saves archived CVars to a configuration file (default: config.cfg)");

    RegisterCommand("host_writeconfig", [](const CommandArgs& args) {
        const std::string_view targetFile = (args.ArgC() > 1) ? args[1] : "config.cfg";
        CVarRegistry::Instance().SaveConfigFile(targetFile);
    }, "Alias for 'writeconfig'");
}

void CVarRegistry::RegisterCVar(CVar* cvar) noexcept {
    if (!cvar) return;
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    for (CVar* existing : m_cvars) {
        if (existing == cvar || existing->GetNameHash() == cvar->GetNameHash()) {
            return;
        }
    }
    m_cvars.push_back(cvar);
}

CVar* CVarRegistry::FindCVar(std::string_view name) noexcept {
    return FindCVar(HashCVarName(name));
}

CVar* CVarRegistry::FindCVar(uint32_t nameHash) noexcept {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    for (CVar* cvar : m_cvars) {
        if (cvar && cvar->GetNameHash() == nameHash) {
            return cvar;
        }
    }
    return nullptr;
}

void CVarRegistry::RegisterCommand(const char* name, CommandCallback callback, const char* description) noexcept {
    if (!name || !callback) return;

    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const uint32_t hash = HashCVarName(name);

    for (auto& entry : m_commands) {
        if (entry.nameHash == hash) {
            entry.callback = callback;
            if (description) {
                std::strncpy(entry.description, description, sizeof(entry.description) - 1);
            }
            return;
        }
    }

    CommandEntry entry{};
    std::strncpy(entry.name, name, sizeof(entry.name) - 1);
    entry.nameHash = hash;
    if (description) {
        std::strncpy(entry.description, description, sizeof(entry.description) - 1);
    }
    entry.callback = callback;
    m_commands.push_back(entry);
}

bool CVarRegistry::AreCheatsAllowed() const noexcept {
    return sv_cheats.GetBool();
}

void CVarRegistry::QueueReplication(const ReplicatedCvarChange& change) noexcept {
    std::lock_guard<std::mutex> lock(m_repMutex);
    if (m_repCount < MAX_REPLICATIONS) {
        m_repQueue[m_repTail] = change;
        m_repTail = (m_repTail + 1) % MAX_REPLICATIONS;
        ++m_repCount;
    } else {
        LOG_WARN(::core::LogCategory::Console, "Replication queue full! Dropping cvar sync for '{}'", change.name);
    }
}

bool CVarRegistry::PopPendingReplication(ReplicatedCvarChange& out) noexcept {
    std::lock_guard<std::mutex> lock(m_repMutex);
    if (m_repCount == 0) {
        return false;
    }
    out = m_repQueue[m_repHead];
    m_repHead = (m_repHead + 1) % MAX_REPLICATIONS;
    --m_repCount;
    return true;
}

bool CVarRegistry::SaveConfigFile(std::string_view filePath) const noexcept {
    const std::string pathStr = std::string(filePath.empty() ? "config.cfg" : filePath);
    
    // Write out to all possible working paths so launching from root or bin/ always sees saved settings
    std::vector<std::string> targetPaths;
    targetPaths.push_back(pathStr);
    if (std::filesystem::exists("../assets") || std::filesystem::exists("../CMakeLists.txt")) {
        targetPaths.push_back("../" + pathStr);
    }
    if (std::filesystem::exists("bin")) {
        targetPaths.push_back("bin/" + pathStr);
    }

    size_t savedCount = 0;
    for (const auto& targetPath : targetPaths) {
        std::ofstream file(targetPath, std::ios::out | std::ios::trunc);
        if (!file.is_open()) continue;

        file << "// =============================================================================\n";
        file << "// 128-Tick Tactical Shooter Configuration File (Source/Quake format)\n";
        file << "// Auto-generated by CVarRegistry::SaveConfigFile\n";
        file << "// =============================================================================\n\n";

        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        savedCount = 0;
        for (const CVar* cvar : m_cvars) {
            if (!cvar) continue;
            // Save CVars with CVAR_ARCHIVE flag
            if ((cvar->GetFlags() & CVAR_ARCHIVE) != 0) {
                file << std::format("{:24} \"{}\"\n", cvar->GetName(), cvar->GetStringView());
                ++savedCount;
            }
        }

        file << "\n// End of configuration\n";
        file.close();
        LOG_INFO(::core::LogCategory::General, "Successfully saved {} archived settings to '{}'", savedCount, targetPath);
    }

    return (savedCount > 0);
}

bool CVarRegistry::LoadConfigFile(std::string_view filePath) noexcept {
    const std::string pathStr = std::string(filePath.empty() ? "config.cfg" : filePath);
    
    // Check fallback locations: current dir, cfg/ directory, bin/ directory
    const std::string searchPaths[] = {
        pathStr,
        "../" + pathStr,
        "bin/" + pathStr,
        "cfg/" + pathStr,
        "../../" + pathStr
    };

    std::string resolvedPath = "";
    for (const auto& sp : searchPaths) {
        if (std::filesystem::exists(sp) && !std::filesystem::is_directory(sp)) {
            resolvedPath = sp;
            break;
        }
    }

    if (resolvedPath.empty()) {
        LOG_INFO(::core::LogCategory::General, "No existing config file found for '{}' (first launch will create it).", pathStr);
        return false;
    }

    return ExecuteConfigFile(resolvedPath);
}

bool CVarRegistry::ExecuteConfigFile(std::string_view filePath) noexcept {
    const std::string pathStr = std::string(filePath);
    std::ifstream file(pathStr);
    if (!file.is_open()) {
        LOG_WARN(::core::LogCategory::Console, "Could not open script/config file '{}'", pathStr);
        return false;
    }

    std::string line;
    size_t executedCount = 0;

    while (std::getline(file, line)) {
        // Strip trailing \r on Windows
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        // Execute valid non-empty non-comment lines
        if (!line.empty()) {
            ExecuteCommand(line);
            ++executedCount;
        }
    }

    file.close();
    LOG_INFO(::core::LogCategory::General, "Executed {} commands from config '{}'", executedCount, pathStr);
    return true;
}

void CVarRegistry::ExecuteCommand(std::string_view commandLine) noexcept {
    // Strip leading/trailing whitespace
    while (!commandLine.empty() && (commandLine.front() == ' ' || commandLine.front() == '\t' || commandLine.front() == '\r' || commandLine.front() == '\n')) {
        commandLine.remove_prefix(1);
    }
    while (!commandLine.empty() && (commandLine.back() == ' ' || commandLine.back() == '\t' || commandLine.back() == '\r' || commandLine.back() == '\n')) {
        commandLine.remove_suffix(1);
    }
    if (commandLine.empty()) return;

    // Ignore comments
    if (commandLine.starts_with("#") || commandLine.starts_with("//")) {
        return;
    }

    LOG_INFO(::core::LogCategory::Console, "> {}", commandLine);

    // Zero-heap-allocation tokenizer
    CommandArgs args;
    size_t i = 0;
    const size_t len = commandLine.size();

    while (i < len && args.ArgC() < CommandArgs::MAX_ARGS) {
        while (i < len && (commandLine[i] == ' ' || commandLine[i] == '\t')) {
            ++i;
        }
        if (i >= len) break;

        if (commandLine[i] == '"') {
            ++i;
            const size_t start = i;
            while (i < len && commandLine[i] != '"') {
                ++i;
            }
            args.AddArg(commandLine.substr(start, i - start));
            if (i < len && commandLine[i] == '"') {
                ++i;
            }
        } else {
            const size_t start = i;
            while (i < len && commandLine[i] != ' ' && commandLine[i] != '\t') {
                ++i;
            }
            args.AddArg(commandLine.substr(start, i - start));
        }
    }

    if (args.ArgC() == 0) return;

    const std::string_view cmdName = args[0];
    const uint32_t cmdHash = HashCVarName(cmdName);

    // 1. Check registered console commands
    CommandCallback cmdCallback = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        for (const auto& entry : m_commands) {
            if (entry.nameHash == cmdHash) {
                cmdCallback = entry.callback;
                break;
            }
        }
    }

    if (cmdCallback) {
        cmdCallback(args);
        return;
    }

    // 2. Check registered CVars
    CVar* cvar = FindCVar(cmdHash);
    if (cvar) {
        if (args.ArgC() == 1) {
            // Print value and documentation
            LOG_INFO(
                ::core::LogCategory::Console,
                "\"{}\" is \"{}\" (default: \"{}\") - {}",
                cvar->GetName(),
                cvar->GetStringView(),
                cvar->GetDefaultStringView(),
                cvar->GetDescription()
            );
        } else {
            // Modify value
            cvar->SetFromString(args[1], false);
        }
        return;
    }

    LOG_WARN(::core::LogCategory::Console, "Unknown command or cvar: '{}'", cmdName);
}

} // namespace core
