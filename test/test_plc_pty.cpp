// 让 glibc 在 -std=c++17(严格 ANSI) 下也暴露 openpty()/ttyname_r() 等 BSD 扩展
#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE 1
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <thread>

#include "PlcStage.h"
#include "Plcserial.h"

/*
 * test_plc_pty —— 用伪终端(pty)模拟一台 HostLink PLC，回归 PlcStage::moveTo 全流程。
 *
 * 平台适配：
 *   macOS / *BSD      openpty() 在 <util.h>
 *   Linux / GNU Hurd  openpty() 在 <pty.h>（glibc < 2.34 需链接 libutil）
 *   Windows           没有 pty，默认跳过；设置 AF_PLC_TEST_PORT=COM3 可对真实串口
 *                     （或 com0com 之类的虚拟串口对）做一次连通性冒烟测试
 *   其它 POSIX        保守跳过，保证始终能编译
 *
 * 环境变量：
 *   AF_PLC_TEST_PORT  非空 -> 走"真实串口冒烟测试"，不再做 pty 模拟
 *   AF_PLC_TEST_BAUD  真实串口波特率，默认 9600
 */

#if defined(_WIN32)
#define AF_TEST_HAS_PTY 0
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
      defined(__OpenBSD__) || defined(__DragonFly__)
#define AF_TEST_HAS_PTY 1
#include <util.h>       // openpty()
#elif defined(__linux__) || defined(__GNU__)
#define AF_TEST_HAS_PTY 1
#include <pty.h>        // openpty()
#else
#define AF_TEST_HAS_PTY 0   // 未知 POSIX 平台：保守跳过
#endif

#if !defined(_WIN32)
#include <fcntl.h>
#include <poll.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

constexpr int kDefaultBaud = 9600;

int envInt(const char* name, int fallback)
{
    const char* raw = std::getenv(name);
    if (raw == nullptr || *raw == '\0') return fallback;
    const int value = std::atoi(raw);
    return value > 0 ? value : fallback;
}

// 真实串口冒烟测试：只验证"能打开并按 7E2 配置成功"，
// 不发送任何 PLC 命令，避免打扰正在运行的产线设备。
int runRealPortSmoke(const std::string& portName, int baud)
{
    PLCSerial serial;
    serial.setPortName(portName);
    serial.setBaudRate(baud);

    const int rc = serial.SerialConnect();
    if (rc != 0) {
        std::cerr << "test_plc_pty: 串口 " << portName << " 连接失败 rc=" << rc << "\n";
        return 1;
    }

    std::cout << "test_plc_pty: 串口 " << portName << " @" << baud
              << " 连接成功，软件计数 Count1..4 = "
              << serial.Count1 << ',' << serial.Count2 << ','
              << serial.Count3 << ',' << serial.Count4 << "\n";
    serial.SerialDisConnect();
    return 0;
}

#if AF_TEST_HAS_PTY

// HostLink 应答帧：body + FCS(2 位十六进制) + '*'
std::string makeHostLinkResponse(const std::string& body)
{
    unsigned char fcs = 0;
    for (char c : body) {
        fcs ^= static_cast<unsigned char>(c);
    }
    char hex[3];
    std::snprintf(hex, sizeof(hex), "%02X", fcs);
    return body + hex + "*\r";
}

void setRaw(int fd)
{
    struct termios tty;
    if (tcgetattr(fd, &tty) != 0) return;
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    tty.c_oflag &= ~OPOST;
    tty.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 1;
    tcsetattr(fd, TCSANOW, &tty);
}

// 模拟 PLC：读 master 侧收到的命令，回对应的 HostLink 应答。
// WD/KR/KS/SC 回 ACK；RD 第一次回"运行中(1)"，之后回"完成(0)"。
void respondLoop(int master, std::atomic<bool>& stop, std::atomic<int>& pollCount)
{
    std::string buffer;
    while (!stop.load()) {
        struct pollfd pfd;
        pfd.fd      = master;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        const int pr = ::poll(&pfd, 1, 50);
        if (pr <= 0 || (pfd.revents & POLLIN) == 0) {
            continue;
        }

        char tmp[256];
        const ssize_t n = ::read(master, tmp, sizeof(tmp));
        if (n <= 0) continue;
        buffer.append(tmp, static_cast<std::size_t>(n));

        std::string::size_type pos;
        while ((pos = buffer.find('\r')) != std::string::npos) {
            std::string frame = buffer.substr(0, pos);
            buffer.erase(0, pos + 1);
            while (!buffer.empty() && buffer.front() == '\n') {
                buffer.erase(0, 1);
            }

            // 去掉尾部 FCS(2) + '*'
            if (frame.size() >= 3 && frame.back() == '*') {
                frame.resize(frame.size() - 3);
            }

            std::string response;
            if (frame.rfind("@00WD", 0) == 0) {
                response = "@00WD00";
            } else if (frame.rfind("@00KR", 0) == 0) {
                response = "@00KR";
            } else if (frame.rfind("@00KS", 0) == 0) {
                response = "@00KS";
            } else if (frame.rfind("@00SC", 0) == 0) {
                response = "@00SC";
            } else if (frame.rfind("@00RD", 0) == 0) {
                const int status = (pollCount.fetch_add(1) == 0) ? 1 : 0;
                char data[5];
                std::snprintf(data, sizeof(data), "%04d", status);
                response = std::string("@00RD00") + data;
            }

            if (response.empty()) continue;
            const std::string out = makeHostLinkResponse(response);
            (void)::write(master, out.data(), out.size());
        }
    }
}

int runPtyTest()
{
    int master = -1;
    int slave  = -1;
    char slaveName[256] = {0};
    if (openpty(&master, &slave, slaveName, nullptr, nullptr) != 0) {
        std::cerr << "test_plc_pty: openpty 失败，跳过\n";
        return 0;
    }

    // 个别实现不回填 name，这里兜底再查一次
    if (slaveName[0] == '\0' &&
        ttyname_r(slave, slaveName, sizeof(slaveName)) != 0) {
        std::cerr << "test_plc_pty: ttyname_r 失败，跳过\n";
        ::close(master);
        ::close(slave);
        return 0;
    }

    setRaw(master);
    const int flags = fcntl(master, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(master, F_SETFL, flags | O_NONBLOCK);
    }

    PLCSerial serial;
    serial.setPortName(slaveName);
    const int connectRc = serial.SerialConnect();
    if (connectRc != 0) {
        std::cerr << "test_plc_pty: SerialConnect 失败 rc=" << connectRc
                  << " port=" << slaveName << "\n";
        ::close(master);
        ::close(slave);
        return 1;
    }

    std::atomic<bool> stop{false};
    std::atomic<int>  pollCount{0};
    std::thread responder(respondLoop, master, std::ref(stop), std::ref(pollCount));

    serial.Serial_Send_SC();

    PlcStage stage(&serial, /*motorIndex=*/1, /*countsPerMicron=*/1.0);
    stage.setSoftLimits(-100.0, 100.0);

    bool moveOk = true;
    try {
        stage.moveTo(5.0);
    } catch (const std::exception& e) {
        std::cerr << "test_plc_pty: moveTo 抛出异常: " << e.what() << "\n";
        moveOk = false;
    }

    stop.store(true);
    responder.join();

    const int    finalCount = serial.Count1;
    const double finalPos   = stage.position();
    serial.SerialDisConnect();
    ::close(master);
    ::close(slave);

    const bool ok = moveOk && (finalCount == 5) && (finalPos == 5.0);
    if (!ok) {
        std::cerr << "test_plc_pty: FAILED moveOk=" << moveOk
                  << " Count1=" << finalCount
                  << " position=" << finalPos << "\n";
        return 1;
    }
    std::cout << "test_plc_pty: all checks passed\n";
    return 0;
}

#endif  // AF_TEST_HAS_PTY

}  // namespace

int main()
{
    const char* realPort = std::getenv("AF_PLC_TEST_PORT");
    if (realPort != nullptr && *realPort != '\0') {
        return runRealPortSmoke(realPort, envInt("AF_PLC_TEST_BAUD", kDefaultBaud));
    }

#if AF_TEST_HAS_PTY
    return runPtyTest();
#else
    std::cout << "test_plc_pty: skipped (本平台无 pty 支持；\n"
                 "            设置 AF_PLC_TEST_PORT=COMx 可对真实串口做冒烟测试)\n";
    return 0;
#endif
}
