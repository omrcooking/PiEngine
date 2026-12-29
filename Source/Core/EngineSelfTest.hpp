#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

struct SelfTestCaseResult {
    std::string name;
    bool passed = false;
    std::string detail;
};

struct SelfTestReport {
    uint32_t passed = 0;
    uint32_t failed = 0;
    std::vector<SelfTestCaseResult> cases;
};

class EngineSelfTest {
public:
    static SelfTestReport RunAll();
};

} // namespace Pi
