#pragma once

#include <cmath>
#include <cstddef>
#include <string>
#include <nlohmann/json.hpp>

// A folder config is a flat JSON object with optional numeric print overrides.
// Keep it independent of SDK structs so loading never changes live settings.
struct FolderPrintConfig
{
    bool hasXDpi;
    bool hasYDpi;
    bool hasInkRatio;
    bool hasFeatherLevel;
    float xdpi;
    long ydpi;
    unsigned int inkRatio;
    unsigned int featherLevel;
    static constexpr int MaxRepeatLayerNum = 1000;
    int repeatLayerNum;

    FolderPrintConfig()
        : hasXDpi(false), hasYDpi(false), hasInkRatio(false), hasFeatherLevel(false),
          xdpi(0), ydpi(0), inkRatio(0), featherLevel(0), repeatLayerNum(1) {}

    bool HasOverrides() const { return hasXDpi || hasYDpi || hasInkRatio || hasFeatherLevel; }

    std::size_t EffectiveLayerCount(std::size_t folderCount) const
    {
        return folderCount == 1 ? static_cast<std::size_t>(repeatLayerNum) : folderCount;
    }
};

class FolderPrintConfigParser
{
public:
    static bool Parse(const std::string& text, FolderPrintConfig& result,
                      std::string& error)
    {
        const auto object = nlohmann::json::parse(text, nullptr, false);
        if (object.is_discarded()) return Fail(error, "Invalid JSON or number out of range.");
        if (!object.is_object()) return Fail(error, "Expected a JSON object.");

        FolderPrintConfig parsed;
        for (const auto& item : object.items())
        {
            const auto& key = item.key();
            if (!item.value().is_number())
            {
                error = key + " must be a JSON number.";
                return false;
            }
            const double value = item.value().get<double>();
            if (key == "xdpi")
            {
                if (!(value > 0 && value <= 2147483647.0))
                    return Fail(error, "xdpi must be positive and <= 2147483647.");
                parsed.xdpi = static_cast<float>(value);
                if (!(parsed.xdpi > 0 && static_cast<double>(parsed.xdpi) <= 2147483647.0))
                    return Fail(error, "xdpi cannot be represented within the supported range.");
                parsed.hasXDpi = true;
            }
            else if (key == "ydpi")
            {
                if (!IntegerInRange(value, 1, 2147483647.0))
                    return Fail(error, "ydpi must be an integer in [1, 2147483647].");
                parsed.ydpi = static_cast<long>(value);
                parsed.hasYDpi = true;
            }
            else if (key == "inkRatio")
            {
                if (!IntegerInRange(value, 1, 8))
                    return Fail(error, "inkRatio must be an integer in [1, 8].");
                parsed.inkRatio = static_cast<unsigned int>(value);
                parsed.hasInkRatio = true;
            }
            else if (key == "featherLevel")
            {
                if (!IntegerInRange(value, 0, 6))
                    return Fail(error, "featherLevel must be an integer in [0, 6].");
                parsed.featherLevel = static_cast<unsigned int>(value);
                parsed.hasFeatherLevel = true;
            }
            else if (key == "repeatLayerNum")
            {
                if (!IntegerInRange(value, 1, FolderPrintConfig::MaxRepeatLayerNum))
                {
                    error = "repeatLayerNum must be an integer in [1, " +
                        std::to_string(FolderPrintConfig::MaxRepeatLayerNum) + "].";
                    return false;
                }
                parsed.repeatLayerNum = static_cast<int>(value);
            }
            else return Fail(error, "Only xdpi, ydpi, inkRatio, featherLevel and repeatLayerNum settings are supported.");
        }
        result = parsed;
        error.clear();
        return true;
    }

private:
    static bool Fail(std::string& error, const char* message)
    {
        error = message;
        return false;
    }

    static bool IntegerInRange(double value, double minimum, double maximum)
    {
        return value >= minimum && value <= maximum && std::trunc(value) == value;
    }
};
