// Standalone parser test: cl /EHsc /I third_party tests\test_folder_print_config.cpp
#include "../NetScanDemo/FolderPrintConfig.h"
#include <iostream>

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __LINE__ << ": " << #expr << '\n'; return 1; \
} } while (false)

int main()
{
    FolderPrintConfig config;
    std::string error;
    CHECK(FolderPrintConfigParser::Parse("{}", config, error));
    CHECK(!config.HasOverrides());
    CHECK(FolderPrintConfigParser::Parse("\xEF\xBB\xBF{}", config, error));
    CHECK(!config.HasOverrides());
    CHECK(FolderPrintConfigParser::Parse(
        R"({"xdpi":1200,"ydpi":300,"inkRatio":2})", config, error));
    CHECK(config.xdpi == 1200 && config.ydpi == 300 && config.inkRatio == 2);
    CHECK(config.HasOverrides() && !config.hasFeatherLevel);

    for (unsigned int level = 0; level <= 6; ++level)
    {
        const std::string json = "{\"featherLevel\":" + std::to_string(level) + "}";
        CHECK(FolderPrintConfigParser::Parse(json, config, error));
        CHECK(config.HasOverrides() && config.hasFeatherLevel && config.featherLevel == level);
    }
    CHECK(FolderPrintConfigParser::Parse(
        R"({"xdpi":1200,"ydpi":300,"inkRatio":2,"featherLevel":3})", config, error));
    CHECK(config.xdpi == 1200 && config.ydpi == 300 && config.inkRatio == 2);
    CHECK(config.hasFeatherLevel && config.featherLevel == 3);

    for (const char* invalid : {R"({"featherLevel":7})", R"({"featherLevel":-1})",
         R"({"featherLevel":1.5})", R"({"featherLevel":"L3"})",
         R"({"inkRatio":0})", R"({"ydpi":0})", R"({"xdpi":1e999})",
         R"({"unknown":1})", "[]", R"({"featherLevel":})"})
    {
        CHECK(!FolderPrintConfigParser::Parse(invalid, config, error));
        CHECK(!error.empty());
        CHECK(config.hasFeatherLevel && config.featherLevel == 3);
    }
}
