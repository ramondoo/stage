#ifndef PLCSTAGE_H
#define PLCSTAGE_H

#include "IStage.h"

#include <memory>
#include <mutex>

class PLCSerial;

/*
 * PlcStage —— 用"欧姆龙 PLC + HostLink 串口"实现的电动台，满足 IStage 接口。
 *
 * 单位约定：
 *   对外统一 µm(double)；PLC 侧是计数(count)，两者通过 countsPerMicron 换算
 *   （countsPerMicron = 1 µm 对应的计数，= 1.0 表示 1 count = 1 µm）。
 *   绝对定位的算法是"目标 count - 当前 count 后走相对距离"，因为 PLC 只提供
 *   相对移动，这样不会累积步距误差。
 *
 * 线程安全：
 *   同一个 PLCSerial 上的所有动作共用一把"链路锁"，所以一块 PLC 下的多个
 *   PlcStage 可以在不同线程里各自调用，串口帧不会互相打断。
 *
 * 错误处理（void 接口唯一可靠的错误通道就是异常）：
 *   参数非法        -> std::invalid_argument
 *   目标越限/溢出   -> std::out_of_range
 *   串口/PLC 失败   -> std::runtime_error（含 PLCSerial::MoveMotorRelative 的错误码）
 *
 * 已知限制：
 *   1) 位置来自 PLCSerial 的软件计数 Count1..4 —— 当前协议只实现了"运行状态"
 *      寄存器，没有位置寄存器可读，所以 moveTo() 抛异常后 position() 仍是上次
 *      成功定位的位置，需要调用方做复位/回零处理；
 *   2) 回零/清错需要上位 PLC 程序提供专用寄存器，本类不猜测位地址，故未实现。
 */
class PlcStage : public af::IStage
{
public:
    // countsPerMicron <= 0 或 motorIndex 不在 1..4 会抛 std::invalid_argument
    PlcStage(PLCSerial *serial, int motorIndex, double countsPerMicron = 1.0);
    ~PlcStage() override = default;

    /* ---------- IStage ---------- */
    // 阻塞式绝对定位：内部走 MoveMotorRelative（已含到位轮询），返回即到位
    void   moveTo(double z) override;
    double position() const override;

    /* ---------- 原 DualAlign 中与电机相关的动作 ---------- */
    void moveRelative(double dz);          // 相对移动（µm）
    // 停止本轴：复位前进/后退触发位（依赖 PLC 程序把触发位作为电平运行信号）
    void stop();

    /* ---------- 标定 / 限位 ---------- */
    // 软限位（µm），与 PLC 侧限位取交集：只会更严，不会放松硬件保护
    void setSoftLimits(double minUm, double maxUm);
    // 软件零点修正（例如 PLC 原点与机械零点不一致时做偏置）
    void resetPosition(double z = 0.0);

    int    motorIndex() const      { return m_motorIndex; }
    double countsPerMicron() const { return m_countsPerMicron; }

private:
    void   moveToLocked(double z);         // 调用前必须已持锁
    int    countNow() const;               // 读本轴软件计数
    void   storeCount(int count);          // 写本轴软件计数
    void   limits(int &front, int &rear) const;  // 读 PLC 侧限位(count)
    int    toCounts(double um) const;      // µm -> count（带取整与溢出检查）
    double toMicrons(int counts) const;    // count -> µm

    PLCSerial                  *m_serial;
    int                         m_motorIndex;
    double                      m_countsPerMicron;
    std::shared_ptr<std::mutex> m_linkMutex;        // 同一 PLCSerial 共享
    mutable std::mutex          m_stateMutex;       // 本轴计数/限位
    bool                        m_hasSoftLimits;
    double                      m_minUm;
    double                      m_maxUm;
};

#endif // PLCSTAGE_H
