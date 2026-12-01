#include "Plcserial.h"

#if !defined(_WIN32) && !defined(__unix__) && !defined(__APPLE__)
#error "PLCSerial supports Windows and POSIX only"
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

#if !defined(_WIN32)
speed_t toSpeed(int baudRate)
{
    switch (baudRate) {
    case 1200:   return B1200;
    case 2400:   return B2400;
    case 4800:   return B4800;
    case 9600:   return B9600;
    case 19200:  return B19200;
    case 38400:  return B38400;
    case 57600:  return B57600;
    case 115200: return B115200;
    default:     return B9600;
    }
}
#endif

void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

int hexValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// 去掉 CR/LF 和空白
std::string trimAscii(std::string text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c != '\r' && c != '\n' && c != ' ' && c != '\t') {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

PLCSerial::~PLCSerial()
{
    closePort();
}

void PLCSerial::setPortName(const std::string& portName)
{
    if (!portName.empty()) {
        portName_ = portName;
    }
}

void PLCSerial::setBaudRate(int baudRate)
{
    if (baudRate > 0) {
        baudRate_ = baudRate;
    }
}

int PLCSerial::SerialConnect()
{
    std::lock_guard<std::mutex> lock(ioMutex_);

#if defined(_WIN32)
    if (handle_ != nullptr) {
        return 0;
    }

    // COM10 及以上必须使用 \\.\COMx 形式；这里统一补全前缀
    std::string path = portName_;
    if (path.rfind("\\\\.\\", 0) != 0) {
        path = "\\\\.\\" + path;
    }

    HANDLE handle = CreateFileA(path.c_str(),
                                GENERIC_READ | GENERIC_WRITE,
                                0,
                                nullptr,
                                OPEN_EXISTING,
                                0,
                                nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return 1;
    }

    DCB dcb;
    std::memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(handle, &dcb)) {
        CloseHandle(handle);
        return 2;
    }

    // 7 数据位 + 偶校验 + 2 停止位，关闭软/硬件流控（与 Omron HostLink 一致）
    dcb.BaudRate = static_cast<DWORD>(baudRate_);
    dcb.ByteSize = 7;
    dcb.Parity   = EVENPARITY;
    dcb.StopBits = TWOSTOPBITS;
    dcb.fBinary  = TRUE;
    dcb.fParity  = TRUE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl  = DTR_CONTROL_ENABLE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fTXContinueOnXoff = TRUE;
    dcb.fOutX = FALSE;
    dcb.fInX  = FALSE;
    dcb.fErrorChar = FALSE;
    dcb.fNull = FALSE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    dcb.fAbortOnError = FALSE;

    if (!SetCommState(handle, &dcb)) {
        CloseHandle(handle);
        return 3;
    }

    COMMTIMEOUTS timeouts;
    std::memset(&timeouts, 0, sizeof(timeouts));
    timeouts.ReadIntervalTimeout        = MAXDWORD;
    timeouts.ReadTotalTimeoutMultiplier = 0;
    timeouts.ReadTotalTimeoutConstant   = 20;
    timeouts.WriteTotalTimeoutMultiplier = 0;
    timeouts.WriteTotalTimeoutConstant   = 1000;
    SetCommTimeouts(handle, &timeouts);

    PurgeComm(handle, PURGE_RXCLEAR | PURGE_TXCLEAR);
    handle_ = handle;
    return 0;
#else
    if (fd_ >= 0) {
        return 0;
    }

    fd_ = ::open(portName_.c_str(), O_RDWR | O_NOCTTY);
    if (fd_ < 0) {
        return 1;
    }

    struct termios tty;
    std::memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd_, &tty) != 0) {
        closePort();
        return 2;
    }

    // 7 数据位 + 偶校验 + 2 停止位，raw 模式（与 Omron HostLink 默认配置一致）
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    tty.c_oflag &= ~OPOST;
    tty.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    tty.c_cflag &= ~(CSIZE | PARENB | PARODD | CSTOPB);
#ifdef CRTSCTS
    tty.c_cflag &= ~CRTSCTS;
#endif
    tty.c_cflag |= (CS7 | PARENB | CSTOPB | CLOCAL | CREAD);
    tty.c_iflag |= INPCK;
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 0;

    const speed_t speed = toSpeed(baudRate_);
    cfsetispeed(&tty, speed);
    cfsetospeed(&tty, speed);

    if (tcsetattr(fd_, TCSANOW, &tty) != 0) {
        closePort();
        return 3;
    }

    tcflush(fd_, TCIOFLUSH);
    return 0;
#endif
}

int PLCSerial::SerialDisConnect()
{
    std::lock_guard<std::mutex> lock(ioMutex_);
    closePort();
    return 0;
}

void PLCSerial::closePort()
{
#if defined(_WIN32)
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
#else
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
#endif
}

int PLCSerial::writeAll(const std::string& data)
{
#if defined(_WIN32)
    if (handle_ == nullptr) {
        return -1;
    }
    size_t offset = 0;
    while (offset < data.size()) {
        const size_t remain = data.size() - offset;
        const DWORD chunk = static_cast<DWORD>(remain > 0xFFFF ? 0xFFFF : remain);
        DWORD written = 0;
        if (!WriteFile(static_cast<HANDLE>(handle_), data.data() + offset,
                       chunk, &written, nullptr)) {
            return -1;
        }
        if (written == 0) {
            return -1;
        }
        offset += written;
    }
    return 0;
#else
    size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n = ::write(fd_, data.data() + offset, data.size() - offset);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        offset += static_cast<size_t>(n);
    }
    return 0;
#endif
}

int PLCSerial::exchange(const std::string& command, std::string& response, int timeoutMs)
{
    std::lock_guard<std::mutex> lock(ioMutex_);
#if defined(_WIN32)
    if (handle_ == nullptr) {
        return -1;
    }
    PurgeComm(static_cast<HANDLE>(handle_), PURGE_RXCLEAR);
#else
    if (fd_ < 0) {
        return -1;
    }
    tcflush(fd_, TCIFLUSH);
#endif

    const std::string full = FCSchange(command);
    if (writeAll(full) != 0) {
        return -2;
    }

#if defined(_WIN32)
    FlushFileBuffers(static_cast<HANDLE>(handle_));
#else
    tcdrain(fd_);
#endif

    response.clear();
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeoutMs);

    char buf[256];
    while (std::chrono::steady_clock::now() < deadline) {
#if defined(_WIN32)
        DWORD n = 0;
        if (!ReadFile(static_cast<HANDLE>(handle_), buf, sizeof(buf), &n, nullptr)) {
            return -4;
        }
        if (n == 0) {
            sleepMs(5);
            continue;
        }
#else
        struct pollfd pfd;
        pfd.fd      = fd_;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        const int pr = ::poll(&pfd, 1, 50);
        if (pr < 0) {
            if (errno == EINTR) continue;
            return -3;
        }
        if (pr == 0 || !(pfd.revents & POLLIN)) {
            continue;
        }

        const ssize_t n = ::read(fd_, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return -4;
        }
        if (n == 0) {
            continue;
        }
#endif
        response.append(buf, static_cast<size_t>(n));
        if (response.find('\r') != std::string::npos ||
            response.find('\n') != std::string::npos) {
            break;
        }
    }

    return response.empty() ? -5 : 0;
}

std::string PLCSerial::FCSchange(const std::string& cmd) const
{
    unsigned char fcs = 0;
    for (char c : cmd) {
        if (c == '\r' || c == '\n') break;
        fcs ^= static_cast<unsigned char>(c);
    }

    char hex[3];
    std::snprintf(hex, sizeof(hex), "%02X", fcs);
    return cmd + hex + "*\r\n";
}

std::string PLCSerial::ReadValueExtractor(const std::string& data) const
{
    // 响应格式（HostLink C-mode RD）：
    //   "@00RD" + 2 位结束码 + 4 位数据 + 2 位 FCS + "*\r"
    const std::string clean = trimAscii(data);
    const std::string::size_type star = clean.find('*');
    const std::size_t headerLen = 7;
    const std::size_t fcsLen    = 2;

    if (star == std::string::npos || star < headerLen + fcsLen) {
        return std::string();
    }

    std::string payload = clean.substr(headerLen, star - fcsLen - headerLen);
    if (payload.size() > 4) {
        payload = payload.substr(payload.size() - 4);
    }
    if (payload.empty()) {
        return std::string();
    }

    unsigned int value = 0;
    for (char c : payload) {
        const int digit = hexValue(c);
        if (digit < 0) {
            return std::string();
        }
        value = (value << 4) | static_cast<unsigned int>(digit);
    }

    // 16 位有符号数
    int signedValue = static_cast<int>(value);
    if (value & 0x8000u) {
        signedValue -= 0x10000;
    }

    char out[16];
    std::snprintf(out, sizeof(out), "%d", signedValue);
    return std::string(out);
}

void PLCSerial::Serial_Send_RD(int cmd)
{
    char body[32];
    std::snprintf(body, sizeof(body), "@00RD%04d0001", cmd);
    std::string response;
    exchange(body, response, 1000);
}

void PLCSerial::Serial_Send_Wd(int cmd, const std::string& number)
{
    char body[32];
    std::snprintf(body, sizeof(body), "@00WD%04d", cmd);
    std::string command(body);
    command += number;

    std::string response;
    exchange(command, response, 1000);
}

void PLCSerial::Serial_Send_WW(int cmd, bool contactSwitch)
{
    const int a = cmd / 100;
    const int b = cmd % 100;

    char body[32];
    std::snprintf(body, sizeof(body), "@00%sWR  %04d%02d",
                  contactSwitch ? "KS" : "KR", a, b);

    std::string response;
    exchange(body, response, 1000);
}

void PLCSerial::Serial_Send_SC()
{
    std::string response;
    exchange("@00SC02", response, 1000);
}

int PLCSerial::readDRegister(int addr, int& value, int timeoutMs)
{
    char body[32];
    std::snprintf(body, sizeof(body), "@00RD%04d0001", addr);

    std::string response;
    const int rc = exchange(body, response, timeoutMs);
    if (rc != 0) {
        return rc;
    }

    const std::string text = ReadValueExtractor(response);
    if (text.empty()) {
        return -6;
    }

    char* end = nullptr;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || (end != nullptr && *end != '\0')) {
        return -6;
    }
    value = static_cast<int>(parsed);
    return 0;
}

int PLCSerial::MoveMotorRelative(int distance, int motorIndex)
{
    if (motorIndex < 1 || motorIndex > 4) {
        return -1;
    }
    if (distance == 0) {
        return 0;
    }

    const long long absDistance =
        distance > 0 ? distance : -static_cast<long long>(distance);
    if (absDistance > 0xFFFF) {
        return -2;
    }

    int writeAddr = 0;
    int readAddr  = 0;
    int triggerA  = 0;
    int current   = 0;
    int frontLimit = 0;
    int rearLimit  = 0;

    switch (motorIndex) {
    case 1:
        writeAddr  = 104;
        readAddr   = 120;
        triggerA   = 11;
        current    = Count1;
        frontLimit = front_limit1;
        rearLimit  = rear_limit1;
        break;
    case 2:
        writeAddr  = 204;
        readAddr   = 220;
        triggerA   = 21;
        current    = Count2;
        frontLimit = front_limit2;
        rearLimit  = rear_limit2;
        break;
    case 3:
        writeAddr  = 304;
        readAddr   = 320;
        triggerA   = 31;
        current    = Count3;
        frontLimit = front_limit3;
        rearLimit  = rear_limit3;
        break;
    case 4:
        writeAddr  = 404;
        readAddr   = 420;
        triggerA   = 41;
        current    = Count4;
        frontLimit = front_limit4;
        rearLimit  = rear_limit4;
        break;
    default:
        return -1;
    }

    // 软件限位保护（直接使用 PLCSerial 时也能拦住越界目标）
    const long long target = static_cast<long long>(current) + distance;
    if (target < rearLimit || target > frontLimit) {
        return -3;
    }

    // 串口是否已打开：Windows 用 handle_，POSIX 用 fd_（不能混用，否则 MSVC 下编译不过）
#if defined(_WIN32)
    if (handle_ == nullptr) {
        return -4;
    }
#else
    if (fd_ < 0) {
        return -4;
    }
#endif

    const int triggerB = (distance > 0) ? 0 : 1;

    // 1. 写入移动距离（绝对值，D 区）
    char wdCmd[32];
    std::snprintf(wdCmd, sizeof(wdCmd), "@00WD%04d%04X",
                  writeAddr, static_cast<unsigned int>(absDistance));

    std::string response;
    if (exchange(wdCmd, response, 1000) != 0) {
        return -5;
    }

    // 2. 复位方向触点 -> 置位触发（与 PLC 程序约定一致）
    char krwrCmd[32];
    char kswrCmd[32];
    std::snprintf(krwrCmd, sizeof(krwrCmd), "@00KRWR  %04d%02d", triggerA, triggerB);
    std::snprintf(kswrCmd, sizeof(kswrCmd), "@00KSWR  %04d%02d", triggerA, triggerB);

    if (exchange(krwrCmd, response, 1000) != 0) {
        return -6;
    }

    sleepMs(20);

    if (exchange(kswrCmd, response, 1000) != 0) {
        return -7;
    }

    // 3. 轮询运行状态：1 = 运行中，0 = 完成
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(60);
    while (std::chrono::steady_clock::now() < deadline) {
        int status = -1;
        const int rc = readDRegister(readAddr, status, 1000);
        if (rc == 0 && status == 0) {
            switch (motorIndex) {
            case 1: Count1 += distance; break;
            case 2: Count2 += distance; break;
            case 3: Count3 += distance; break;
            case 4: Count4 += distance; break;
            default: break;
            }
            return 0;
        }
        sleepMs(100);
    }

    return -8;
}

