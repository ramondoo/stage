#include "PlcStage.h"
#include "Plcserial.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

namespace {

// ---------------------------------------------------------------------------
// 同一块 PLC（同一个 PLCSerial*）共享一把链路锁：MoveMotorRelative 内部是
// "写 D 区 -> 触发 W 位 -> 轮询状态" 的多帧事务，其它轴插进来就会串帧。
// ---------------------------------------------------------------------------
std::mutex g_registryGuard;
std::map<PLCSerial *, std::weak_ptr<std::mutex> > g_linkMutexes;

std::shared_ptr<std::mutex> sharedLinkMutex(PLCSerial *serial)
{
    std::lock_guard<std::mutex> lock(g_registryGuard);
    std::weak_ptr<std::mutex> &slot = g_linkMutexes[serial];
    std::shared_ptr<std::mutex> sp = slot.lock();
    if (!sp) {
        sp = std::make_shared<std::mutex>();
        slot = sp;
    }
    return sp;
}

// 与 PLCSerial::Serial_Send_WW 的编码规则一致：
//   cmd = (轴号*10 + 1)*100 + 位偏移，例如 1100 -> W11.00，2101 -> W21.01
// 注意不是 W10.00/W20.00：原 DualAlign 代码里轴 1 对应 W11.xx、轴 2 对应 W21.xx。
int wCode(int motorIndex, int bitOffset)
{
    return (motorIndex * 10 + 1) * 100 + bitOffset;
}

const int kForwardBit = 0;   // Wx0.00 前进触发
const int kBackwardBit = 1;  // Wx0.01 后退触发

} // namespace

PlcStage::PlcStage(PLCSerial *serial, int motorIndex, double countsPerMicron)
    : m_serial(serial)
    , m_motorIndex(motorIndex)
    , m_countsPerMicron(countsPerMicron)
    , m_hasSoftLimits(false)
    , m_minUm(0.0)
    , m_maxUm(0.0)
{
    if (serial == nullptr) {
        throw std::invalid_argument("PlcStage: PLCSerial 为空指针");
    }
    if (motorIndex < 1 || motorIndex > 4) {
        throw std::invalid_argument("PlcStage: 电机号必须是 1~4，收到 "
                                    + std::to_string(motorIndex));
    }
    if (!std::isfinite(countsPerMicron) || countsPerMicron <= 0.0) {
        throw std::invalid_argument("PlcStage: countsPerMicron 必须是正的有限数");
    }
    m_linkMutex = sharedLinkMutex(serial);
}

/* ----------------------------- IStage ----------------------------- */

double PlcStage::position() const
{
    std::lock_guard<std::mutex> linkLock(*m_linkMutex);
    std::lock_guard<std::mutex> stateLock(m_stateMutex);
    return toMicrons(countNow());
}

void PlcStage::moveTo(double z)
{
    if (!std::isfinite(z)) {
        throw std::invalid_argument("PlcStage::moveTo: 目标位置不是有限数");
    }
    std::lock_guard<std::mutex> linkLock(*m_linkMutex);
    std::lock_guard<std::mutex> stateLock(m_stateMutex);
    moveToLocked(z);
}

/* ------------------------- 额外电机动作 --------------------------- */

void PlcStage::moveRelative(double dz)
{
    if (!std::isfinite(dz)) {
        throw std::invalid_argument("PlcStage::moveRelative: 距离不是有限数");
    }
    std::lock_guard<std::mutex> linkLock(*m_linkMutex);
    std::lock_guard<std::mutex> stateLock(m_stateMutex);
    moveToLocked(toMicrons(countNow()) + dz);
}

void PlcStage::stop()
{
    std::lock_guard<std::mutex> linkLock(*m_linkMutex);
    std::lock_guard<std::mutex> stateLock(m_stateMutex);

    // 触发位为电平信号：同时复位前进/后退触发
    m_serial->Serial_Send_WW(wCode(m_motorIndex, kForwardBit), false);
    m_serial->Serial_Send_WW(wCode(m_motorIndex, kBackwardBit), false);
}

/* ---------------------------- 标定 -------------------------------- */

void PlcStage::setSoftLimits(double minUm, double maxUm)
{
    if (!std::isfinite(minUm) || !std::isfinite(maxUm) || minUm >= maxUm) {
        throw std::invalid_argument("PlcStage::setSoftLimits: 限位无效");
    }
    std::lock_guard<std::mutex> linkLock(*m_linkMutex);
    std::lock_guard<std::mutex> stateLock(m_stateMutex);
    m_minUm         = minUm;
    m_maxUm         = maxUm;
    m_hasSoftLimits = true;
}

void PlcStage::resetPosition(double z)
{
    if (!std::isfinite(z)) {
        throw std::invalid_argument("PlcStage::resetPosition: 位置不是有限数");
    }
    std::lock_guard<std::mutex> linkLock(*m_linkMutex);
    std::lock_guard<std::mutex> stateLock(m_stateMutex);
    storeCount(toCounts(z));
}

/* --------------------------- 内部实现 ----------------------------- */

void PlcStage::moveToLocked(double z)
{
    const int target = toCounts(z);

    // 有效限位 = PLC 限位 ∩ 用户软限位（取交集，只会更严）
    int front = 0;
    int rear  = 0;
    limits(front, rear);
    int lo = rear;
    int hi = front;
    if (m_hasSoftLimits) {
        lo = std::max(lo, toCounts(m_minUm));
        hi = std::min(hi, toCounts(m_maxUm));
    }

    if (target > hi || target < lo) {
        throw std::out_of_range("PlcStage::moveTo: 目标越限, 目标=" + std::to_string(target)
                                + " count, 允许范围 [" + std::to_string(lo)
                                + ", " + std::to_string(hi) + "] (轴 "
                                + std::to_string(m_motorIndex) + ")");
    }

    const int delta = target - countNow();
    if (delta == 0) {
        return;                        // 已到位，不发任何串口帧
    }

    const int rc = m_serial->MoveMotorRelative(delta, m_motorIndex);
    if (rc != 0) {
        throw std::runtime_error("PlcStage::moveTo 失败(轴 " + std::to_string(m_motorIndex)
                                 + "), MoveMotorRelative rc=" + std::to_string(rc));
    }
    // 成功时 PLCSerial 内部已执行 CountN += delta，软件位置即目标值，无需再写。
}

int PlcStage::countNow() const
{
    switch (m_motorIndex) {
    case 1:  return m_serial->Count1;
    case 2:  return m_serial->Count2;
    case 3:  return m_serial->Count3;
    case 4:  return m_serial->Count4;
    default: return 0;
    }
}

void PlcStage::storeCount(int count)
{
    switch (m_motorIndex) {
    case 1:  m_serial->Count1 = count; break;
    case 2:  m_serial->Count2 = count; break;
    case 3:  m_serial->Count3 = count; break;
    case 4:  m_serial->Count4 = count; break;
    default: break;
    }
}

void PlcStage::limits(int &front, int &rear) const
{
    switch (m_motorIndex) {
    case 1:  front = m_serial->front_limit1; rear = m_serial->rear_limit1; break;
    case 2:  front = m_serial->front_limit2; rear = m_serial->rear_limit2; break;
    case 3:  front = m_serial->front_limit3; rear = m_serial->rear_limit3; break;
    case 4:  front = m_serial->front_limit4; rear = m_serial->rear_limit4; break;
    default: front = 0; rear = 0; break;
    }
}

int PlcStage::toCounts(double um) const
{
    const double raw = um * m_countsPerMicron;
    if (!std::isfinite(raw) || std::fabs(raw) > 2147483647.0) {
        throw std::out_of_range("PlcStage: 位置超出 int 计数范围");
    }
    return static_cast<int>(std::lround(raw));
}

double PlcStage::toMicrons(int counts) const
{
    return static_cast<double>(counts) / m_countsPerMicron;
}
