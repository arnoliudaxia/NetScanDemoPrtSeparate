// Run from the repo root in a Visual Studio Developer Command Prompt:
// cl /EHsc /I third_party tests\test_nlohmann_json.cpp && test_nlohmann_json.exe
#include <nlohmann/json.hpp>
#include <iostream>

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __LINE__ << ": " << #expr << '\n'; return 1; \
} } while (false)

int main()
{
    using nlohmann::json;
    json value = json::parse(R"({
        "print": {"xdpi": 1200, "featherLevel": 3},
        "layers": [1, 2],
        "enabled": true
    })");
    CHECK(value.at("print").at("xdpi").get<int>() == 1200);
    CHECK(value.at("layers").at(1).get<int>() == 2);
    CHECK(value.at("enabled").get<bool>());

    value["print"]["featherLevel"] = 6;
    const auto decoded = json::parse(value.dump());
    CHECK(decoded == value);
    CHECK(decoded.at("print").at("featherLevel").get<int>() == 6);
    CHECK(json::parse("{\"xdpi\":}", nullptr, false).is_discarded());
    return 0;
}
