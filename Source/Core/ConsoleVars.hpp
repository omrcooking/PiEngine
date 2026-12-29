#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

struct CVarInfo {
    std::string name;
    float value = 0.0f;
    float defaultValue = 0.0f;
    float minValue = 0.0f;
    float maxValue = 1.0f;
    std::string description;
    bool isBool = false;
    bool isInt = false;
};

class ConsoleVars {
public:
    using StatProvider = std::function<std::string(const std::string& statKind)>;
    using ChangeCallback = std::function<void(const std::string& name, float value)>;

    static ConsoleVars& Instance();

    bool Has(const std::string& name) const;
    float GetFloat(const std::string& name, float fallback = 0.0f) const;
    bool GetBool(const std::string& name, bool fallback = false) const;
    int GetInt(const std::string& name, int fallback = 0) const;

    bool SetFloat(const std::string& name, float value, std::string* outMessage = nullptr);
    bool Reset(const std::string& name);
    void ResetAll();

    // 0=Low, 1=Medium, 2=High, 3=Epic, 4=Cinematic
    bool ApplyScalabilityPreset(int level, std::string* outMessage = nullptr);
    static const char* ScalabilityPresetName(int level);

    std::vector<CVarInfo> List() const;

    void SetStatProvider(StatProvider cb);
    StatProvider GetStatProvider() const;
    void SetChangeCallback(ChangeCallback cb);

    // Returns true if command was handled as a console variable / stat / help command.
    // Returns false when caller should fall back to Lua REPL execution.
    bool ExecuteCommand(const std::string& commandLine, std::string& outResponse);

private:
    ConsoleVars();
    void RegisterDefault(const char* name, float defVal, float minVal, float maxVal,
                         const char* desc, bool isBool = false, bool isInt = false);

    mutable std::mutex mutex_;
    std::unordered_map<std::string, CVarInfo> vars_;
    std::vector<std::string> order_;
    StatProvider statProvider_;
    ChangeCallback changeCallback_;
};

} // namespace Pi
