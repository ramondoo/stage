#ifndef PLCSERIAL_H
#define PLCSERIAL_H

#include <mutex>
#include <string>

/*
 * PLCSerial —— 欧姆龙 PLC HostLink 串口通信。
 * 
 *   - 串口打开/关闭与参数配置（7 数据位、偶校验、2 停止位，默认 9600）
 *   - HostLink 命令收发与 FCS 校验
 *   - 写 D 区距离、读 D 区运行状态、操作 W 区触点
 *   - MoveMotorRelative：写距离 -> 触发方向 -> 轮询运行状态直到完成
 *
 * 线程安全：内部用 ioMutex_ 串行化所有串口事务；PlcStage 另有一把
 * 同一 PLCSerial 共享的链路锁，保证多轴不会互相插帧。
 */
class PLCSerial
{
public:
    PLCSerial() = default;
    ~PLCSerial();

    PLCSerial(const PLCSerial&) = delete;
    PLCSerial& operator=(const PLCSerial&) = delete;

    // 串口配置（需在 SerialConnect 之前调用）
    void setPortName(const std::string& portName);
    void setBaudRate(int baudRate);

    // 返回 0 成功；非 0 失败
    int SerialConnect();
    int SerialDisConnect();

    // 相对移动（count），返回 0 成功
    int MoveMotorRelative(int distance, int motorIndex);

    // HostLink 命令（内部自动追加 FCS），供诊断/扩展使用
    void Serial_Send_RD(int cmd);
    void Serial_Send_Wd(int cmd, const std::string& number);
    void Serial_Send_WW(int cmd, bool contactSwitch);
    void Serial_Send_SC();

    // HostLink 工具函数
    std::string FCSchange(const std::string& cmd) const;
    std::string ReadValueExtractor(const std::string& data) const;

    // 记录当前位置（count）
    int Count1 = 0;
    int Count2 = 0;
    int Count3 = 0;
    int Count4 = 0;

    // 前限位（count）
    int front_limit1 = 1125;
    int front_limit2 = 1125;
    int front_limit3 = 1125;
    int front_limit4 = 1125;

    // 后限位（count）
    int rear_limit1 = -390;
    int rear_limit2 = -120;
    int rear_limit3 = -120;
    int rear_limit4 = -120;

private:
    void closePort();
    int  writeAll(const std::string& data);
    // 发送一条 HostLink 命令并等待响应，返回 0 成功
    int  exchange(const std::string& command, std::string& response, int timeoutMs);
    int  readDRegister(int addr, int& value, int timeoutMs);

#if defined(_WIN32)
    void*       handle_ = nullptr;  // Win32 HANDLE
    std::string portName_ = "COM1";
#else
    int         fd_ = -1;
    std::string portName_ = "/dev/ttyS1";
#endif
    int         baudRate_ = 9600;
    std::mutex  ioMutex_;
};

#endif  // PLCSERIAL_H
