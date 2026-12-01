#include <cassert>
#include <iostream>
#include <string>

#include "Plcserial.h"

int main()
{
    PLCSerial serial;

    // FCS 计算："@00SC02" 的异或校验应为 0x52
    const std::string sc = serial.FCSchange("@00SC02");
    assert(sc == "@00SC0252*\r\n");

    // HostLink RD 响应："@00RD" + 结束码 00 + 数据 0001 + FCS + "*"
    assert(serial.ReadValueExtractor("@00RD000001AB*") == "1");
    assert(serial.ReadValueExtractor("@00RD000000AB*") == "0");
    assert(serial.ReadValueExtractor("garbage").empty());

    std::cout << "test_plc_serial: all checks passed\n";
    return 0;
}
