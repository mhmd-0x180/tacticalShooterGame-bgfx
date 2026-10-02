#pragma once

#include "core/Logger.hpp"

#include <cstdint>
#include <string_view>
#include <atomic>
#include <array>
#include <functional>
#include <mutex>
#include <vector>
#include <cstring>

namespace core {

// -----------------------------------------------------------------------------
// 1. CVar Flags & Types
// -----------------------------------------------------------------------------
enum CVarFlags : uint32_t {
    CVAR_NONE        = 0,
    CVAR_CHEAT       = 1 << 0, // Only modifiable if sv_cheats is 1 (or dev builds)
    CVAR_ARCHIVE     = 1 << 1, // Persisted to user configuration file
    CVAR_REPLICATED  = 1 << 2, // Server broadcasts value changes to connected clients
};

enum class CVarType : uint8_t {
    Bool = 0,
    Int,
    Float,
    String
};

// -----------------------------------------------------------------------------
// 2. Replication Payload
// -----------------------------------------------------------------------------
struct ReplicatedCvarChange {
    uint32_t nameHash{0};
    char     name[64]{};
    char     stringValue[64]{};
    CVarType type{CVarType::Bool};
    union {
        bool    boolVal;
        int32_t intVal;
        float   floatVal;
    } value{};
};

// -----------------------------------------------------------------------------
// 3. Constexpr Case-Insensitive FNV-1a Hash
// -----------------------------------------------------------------------------
constexpr uint32_t HashCVarName(std::string_view str) noexcept {
    uint32_t hash = 2166136261u;
    for (char c : str) {
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
        hash ^= static_cast<uint32_t>(static_cast<unsigned char>(lower));
        hash *= 16777619u;
    }
    return hash;
}

// -----------------------------------------------------------------------------
// 4. Command Arguments Tokenizer Result
// -----------------------------------------------------------------------------
class CommandArgs {
public:
    static constexpr size_t MAX_ARGS = 16;

    CommandArgs() noexcept = default;

    void AddArg(std::string_view arg) noexcept {
        if (m_count < MAX_ARGS) {
            m_args[m_count++] = arg;
        }
    }

    [[nodiscard]] size_t ArgC() const noexcept { return m_count; }
    [[nodiscard]] std::string_view ArgV(size_t index) const noexcept {
        if (index < m_count) return m_args[index];
        return {};
    }

    [[nodiscard]] std::string_view operator[](size_t index) const noexcept {
        return ArgV(index);
    }

private:
    std::array<std::string_view, MAX_ARGS> m_args{};
    size_t m_count{0};
};

// -----------------------------------------------------------------------------
// 5. CVar Representation with Lock-Free Hot Path Reads
// -----------------------------------------------------------------------------
class CVar {
public:
    CVar(const char* name, bool defaultVal, uint32_t flags, const char* description) noexcept;
    CVar(const char* name, int32_t defaultVal, uint32_t flags, const char* description) noexcept;
    CVar(const char* name, float defaultVal, uint32_t flags, const char* description) noexcept;
    CVar(const char* name, const char* defaultVal, uint32_t flags, const char* description) noexcept;

    ~CVar() noexcept = default;

    CVar(const CVar&) = delete;
    CVar& operator=(const CVar&) = delete;
    CVar(CVar&&) = delete;
    CVar& operator=(CVar&&) = delete;

    // --- Lock-Free Hot Path Reads (No Mutex, No Allocations) ---
    [[nodiscard]] inline bool GetBool() const noexcept {
        return m_valBool.load(std::memory_order_relaxed);
    }

    [[nodiscard]] inline int32_t GetInt() const noexcept {
        return m_valInt.load(std::memory_order_relaxed);
    }

    [[nodiscard]] inline float GetFloat() const noexcept {
        return m_valFloat.load(std::memory_order_relaxed);
    }

    inline void GetString(char* outBuffer, size_t maxLen) const noexcept {
        if (!outBuffer || maxLen == 0) return;
        const uint32_t idx = m_activeStringIdx.load(std::memory_order_acquire);
        std::strncpy(outBuffer, m_stringBuffers[idx], maxLen - 1);
        outBuffer[maxLen - 1] = '\0';
    }

    [[nodiscard]] inline std::string_view GetStringView() const noexcept {
        const uint32_t idx = m_activeStringIdx.load(std::memory_order_acquire);
        return std::string_view(m_stringBuffers[idx]);
    }

    // --- Setters (Invoked by Command Dispatcher or Network Replication) ---
    bool SetBool(bool val, bool fromReplication = false) noexcept;
    bool SetInt(int32_t val, bool fromReplication = false) noexcept;
    bool SetFloat(float val, bool fromReplication = false) noexcept;
    bool SetString(std::string_view val, bool fromReplication = false) noexcept;
    bool SetFromString(std::string_view val, bool fromReplication = false) noexcept;

    void ResetToDefault() noexcept;

    // --- Metadata ---
    [[nodiscard]] std::string_view GetName() const noexcept { return m_name; }
    [[nodiscard]] uint32_t GetNameHash() const noexcept { return m_nameHash; }
    [[nodiscard]] std::string_view GetDescription() const noexcept { return m_description; }
    [[nodiscard]] uint32_t GetFlags() const noexcept { return m_flags; }
    [[nodiscard]] CVarType GetType() const noexcept { return m_type; }

    [[nodiscard]] bool HasFlag(uint32_t flag) const noexcept { return (m_flags & flag) != 0; }
    [[nodiscard]] bool IsCheat() const noexcept { return HasFlag(CVAR_CHEAT); }
    [[nodiscard]] bool IsReplicated() const noexcept { return HasFlag(CVAR_REPLICATED); }
    [[nodiscard]] bool IsArchive() const noexcept { return HasFlag(CVAR_ARCHIVE); }

    [[nodiscard]] std::string_view GetDefaultStringView() const noexcept { return m_defaultString; }

private:
    char        m_name[64]{};
    char        m_description[128]{};
    uint32_t    m_nameHash{0};
    uint32_t    m_flags{CVAR_NONE};
    CVarType    m_type{CVarType::Bool};

    // Hot atomic values
    std::atomic<bool>     m_valBool{false};
    std::atomic<int32_t>  m_valInt{0};
    std::atomic<float>    m_valFloat{0.0f};

    // Double-buffered lock-free string representation
    char                  m_stringBuffers[2][64]{};
    std::atomic<uint32_t> m_activeStringIdx{0};

    // Defaults for queries/reset
    bool                  m_defaultBool{false};
    int32_t               m_defaultInt{0};
    float                 m_defaultFloat{0.0f};
    char                  m_defaultString[64]{};
};

// -----------------------------------------------------------------------------
// 6. CVar & Command Dispatcher Registry
// -----------------------------------------------------------------------------
using CommandCallback = void(*)(const CommandArgs& args);

class CVarRegistry {
public:
    static CVarRegistry& Instance() noexcept;

    void RegisterCVar(CVar* cvar) noexcept;
    [[nodiscard]] CVar* FindCVar(std::string_view name) noexcept;
    [[nodiscard]] CVar* FindCVar(uint32_t nameHash) noexcept;

    void RegisterCommand(const char* name, CommandCallback callback, const char* description = "") noexcept;
    void ExecuteCommand(std::string_view commandLine) noexcept;

    void QueueReplication(const ReplicatedCvarChange& change) noexcept;
    bool PopPendingReplication(ReplicatedCvarChange& out) noexcept;

    [[nodiscard]] bool AreCheatsAllowed() const noexcept;

    /// Configuration File Persistence (Valve / Source Engine style autoexec / config.cfg)
    bool SaveConfigFile(std::string_view filePath = "config.cfg") const noexcept;
    bool LoadConfigFile(std::string_view filePath = "config.cfg") noexcept;
    bool ExecuteConfigFile(std::string_view filePath) noexcept;

    template <typename Fn>
    void ForEachCVar(Fn&& fn) {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        for (CVar* cvar : m_cvars) {
            fn(*cvar);
        }
    }

private:
    CVarRegistry() noexcept;
    ~CVarRegistry() noexcept = default;

    struct CommandEntry {
        char            name[64]{};
        uint32_t        nameHash{0};
        char            description[128]{};
        CommandCallback callback{nullptr};
    };

    mutable std::recursive_mutex        m_mutex{};
    std::vector<CVar*>                  m_cvars{};
    std::vector<CommandEntry>           m_commands{};

    // Replication queue: fixed ring buffer with zero allocations
    static constexpr size_t MAX_REPLICATIONS = 128;
    mutable std::mutex                  m_repMutex{};
    std::array<ReplicatedCvarChange, MAX_REPLICATIONS> m_repQueue{};
    size_t                              m_repHead{0};
    size_t                              m_repTail{0};
    size_t                              m_repCount{0};
};

// -----------------------------------------------------------------------------
// 7. Global Helper API
// -----------------------------------------------------------------------------
inline void ExecuteCommand(std::string_view commandLine) noexcept {
    CVarRegistry::Instance().ExecuteCommand(commandLine);
}

inline bool PopPendingReplication(ReplicatedCvarChange& out) noexcept {
    return CVarRegistry::Instance().PopPendingReplication(out);
}

inline CVar* FindCVar(std::string_view name) noexcept {
    return CVarRegistry::Instance().FindCVar(name);
}

inline CVar* FindCVar(uint32_t nameHash) noexcept {
    return CVarRegistry::Instance().FindCVar(nameHash);
}

inline bool SaveConfigFile(std::string_view filePath = "config.cfg") noexcept {
    return CVarRegistry::Instance().SaveConfigFile(filePath);
}

inline bool LoadConfigFile(std::string_view filePath = "config.cfg") noexcept {
    return CVarRegistry::Instance().LoadConfigFile(filePath);
}

inline bool ExecuteConfigFile(std::string_view filePath) noexcept {
    return CVarRegistry::Instance().ExecuteConfigFile(filePath);
}

namespace ConsoleVariables {
    inline bool GetBool(std::string_view name, bool defaultVal = false) noexcept {
        auto* cvar = FindCVar(name);
        return cvar ? cvar->GetBool() : defaultVal;
    }
}

// -----------------------------------------------------------------------------
// 8. Static Registration & Declaration Macros
// -----------------------------------------------------------------------------
#define REGISTER_CVAR(name, defaultValue, flags, description) \
    ::core::CVar name(#name, (defaultValue), (flags), (description))

#define DECLARE_CVAR(name) extern ::core::CVar name

// -----------------------------------------------------------------------------
// 9. Essential Tactical Engine CVars
// -----------------------------------------------------------------------------
DECLARE_CVAR(cl_drawhitboxes);
DECLARE_CVAR(cl_showtelemetry);
DECLARE_CVAR(cl_shownetghost);
DECLARE_CVAR(cl_shownettimeline);
DECLARE_CVAR(net_dumptick);
DECLARE_CVAR(net_fakeping);
DECLARE_CVAR(net_fakeloss);
DECLARE_CVAR(r_showCollision);
DECLARE_CVAR(r_drawbullettracer);
DECLARE_CVAR(r_drawbulletimpact);
DECLARE_CVAR(sv_cheats);
DECLARE_CVAR(sv_airaccelerate);
DECLARE_CVAR(sv_air_max_wishspeed);
DECLARE_CVAR(r_map_scale);
DECLARE_CVAR(r_map_name);
DECLARE_CVAR(cl_infinite_ammo);
DECLARE_CVAR(r_api);
DECLARE_CVAR(sensitivity);
DECLARE_CVAR(m_yaw);
DECLARE_CVAR(m_pitch);
DECLARE_CVAR(volume_master);
DECLARE_CVAR(volume_sfx);
DECLARE_CVAR(volume_weapon);
DECLARE_CVAR(volume_footstep);
DECLARE_CVAR(volume_ui);
DECLARE_CVAR(volume_ambient);
DECLARE_CVAR(viewmodel_offset_x);
DECLARE_CVAR(viewmodel_offset_y);
DECLARE_CVAR(viewmodel_offset_z);
DECLARE_CVAR(viewmodel_pitch);
DECLARE_CVAR(viewmodel_yaw);
DECLARE_CVAR(viewmodel_roll);
DECLARE_CVAR(viewmodel_fov);

} // namespace core
