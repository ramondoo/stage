#include <cmath>
#include <iostream>
#include <stdexcept>

#include "PlcStage.h"
#include "Plcserial.h"

namespace {

bool closeTo(double a, double b)
{
    return std::fabs(a - b) < 1e-9;
}

}  // namespace

int main()
{
    // 不连接串口，仅验证 PlcStage 的参数校验、软限位与计数换算。
    // moveTo(0) 与当前位置相同，不会触发串口 I/O。
    PLCSerial serial;
    PlcStage stage(&serial, /*motorIndex=*/1, /*countsPerMicron=*/1.0);

    if (!closeTo(stage.position(), 0.0)) {
        std::cerr << "test_plc_stage: initial position is not 0\n";
        return 1;
    }

    stage.moveTo(0.0);

    bool invalidLimits = false;
    try {
        stage.setSoftLimits(10.0, 10.0);
    } catch (const std::invalid_argument&) {
        invalidLimits = true;
    }
    if (!invalidLimits) {
        std::cerr << "test_plc_stage: invalid soft limits accepted\n";
        return 1;
    }

    stage.setSoftLimits(-100.0, 100.0);

    bool outOfRange = false;
    try {
        stage.moveTo(200.0);  // 软限位 [-100, 100]
    } catch (const std::out_of_range&) {
        outOfRange = true;
    }
    if (!outOfRange) {
        std::cerr << "test_plc_stage: out-of-range move accepted\n";
        return 1;
    }

    bool badMotor = false;
    try {
        PlcStage bad(&serial, /*motorIndex=*/5, 1.0);
    } catch (const std::invalid_argument&) {
        badMotor = true;
    }
    if (!badMotor) {
        std::cerr << "test_plc_stage: invalid motor index accepted\n";
        return 1;
    }

    bool badScale = false;
    try {
        PlcStage bad(&serial, /*motorIndex=*/1, /*countsPerMicron=*/0.0);
    } catch (const std::invalid_argument&) {
        badScale = true;
    }
    if (!badScale) {
        std::cerr << "test_plc_stage: invalid countsPerMicron accepted\n";
        return 1;
    }

    PlcStage scaled(&serial, /*motorIndex=*/2, /*countsPerMicron=*/10.0);
    if (!closeTo(scaled.position(), 0.0)) {
        std::cerr << "test_plc_stage: scaled initial position is not 0\n";
        return 1;
    }

    std::cout << "test_plc_stage: all checks passed\n";
    return 0;
}
