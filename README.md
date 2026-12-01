# stage —— 电动 z 轴台控制模块（欧姆龙 PLC + HostLink 串口）

一个**可独立编译**的小型 C++17 静态库：把「电动 z 轴台」抽象成 `af::IStage` 接口，
并给出一份基于 **欧姆龙 PLC HostLink 串口协议** 的实现（`PlcStage` + `PLCSerial`），
外加一个纯软件的 `af::SimulatedStage` 用于离线开发/自测。

- 无第三方依赖（不需要 protobuf / gRPC / Alignment SDK），只依赖 C++17 + 标准库 + Threads
- Windows（MSVC）与 Linux（GCC/Clang）都可编译
- 自带 CTest 测试（含用 pty 模拟 PLC 的端到端用例）
- 支持 `install` + `find_package(af_stage CONFIG)`，可直接被别的工程消费

---

## 1. 目录结构

```
stage/
├── CMakeLists.txt            # 唯一构建入口（本文件自己 project()，可单独编译）
├── cmake/
│   └── af_stageConfig.cmake.in   # 安装后供 find_package 使用的包配置模板
├── include/                  # 对外公开头文件（安装到 <prefix>/include/af_stage）
│   ├── IStage.h              # IStage 接口 + SimulatedStage
│   └── PlcStage.h            # 基于 PLC 的 IStage 实现
├── source/                   # 实现（其中 Plcserial.h 因 PlcStage 的构造函数需要而一并安装）
│   ├── Plcserial.h/.cpp      # HostLink 串口/协议层
│   ├── PlcStage.cpp          # 轴逻辑：µm <-> count、软限位、链路锁
│   └── simulated_stage.cpp   # SimulatedStage 实现
└── test/                     # CTest 用例
    ├── CMakeLists.txt
    ├── test_plc_serial.cpp   # FCS 校验 / 响应解析（纯计算，无串口）
    ├── test_plc_stage.cpp    # 参数校验 / 软限位 / 计数换算（无串口）
    └── test_plc_pty.cpp      # 用 pty 模拟 PLC 跑 moveTo 全流程；Windows 自动跳过
```

---

## 2. 环境要求

| 项目 | 要求 |
| --- | --- |
| CMake | **>= 3.16**（`cmake --version` 查看） |
| C++ | C++17（工程内已强制 `cxx_std_17`，不受外层 `CMAKE_CXX_STANDARD` 影响） |
| 线程库 | 必须能找到 `Threads`（`find_package(Threads REQUIRED)`） |
| 系统 | Windows 10/11、Windows Server（MSVC 2019/2022）；Linux（GCC 8+ / Clang 7+） |

Windows 需要安装 **Visual Studio 2022 Build Tools** 或 **Visual Studio 2022**，
并勾选「使用 C++ 的桌面开发」工作负载（包含 MSVC 编译器 + Windows SDK）。

---

## 3. Windows 编译（MSVC + Visual Studio 2022）

下面所有命令在 **cmd.exe** 里执行即可（VS 生成器不需要先开开发者命令行）。
仓库假设放在 `D:\code\stage`，按自己实际路径替换。

### 3.1 配置（生成解决方案）

```bat
cd /d D:\code\stage
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_INSTALL_PREFIX="D:/install/stage"
```

- `-A x64` 生成 64 位工程（要 32 位就 `-A Win32`）
- `-DCMAKE_INSTALL_PREFIX` 只在**需要安装**时有用（见第 6 节），不装可以省略

### 3.2 编译

```bat
cmake --build build --config Release -j 4
```

产物（`--config Release` 可换成 `Debug`）：

```
build\Release\af_stage.lib          <- 静态库
build\Release\test_plc_serial.exe   <- 测试程序（AF_BUILD_TESTS=ON 时）
build\Release\test_plc_stage.exe
build\Release\test_plc_pty.exe
```

### 3.3 跑测试

```bat
ctest --test-dir build -C Release --output-on-failure
```

> 多配置生成器（VS）必须带 `-C Release`（或 `-C Debug`），否则 ctest 找不到 exe。

### 3.4 安装（可选）

```bat
cmake --build build --config Release --target install -j 4
```

### 3.5 用 Visual Studio 打开

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
start build\af_stage_standalone.sln
```

（解决方案名取自 `CMakeLists.txt` 里的 `project(af_stage_standalone ...)`。）

### 3.6（可选）用 Ninja 生成器

在「**x64 Native Tools Command Prompt for VS 2022**」里：

```bat
cmake -S . -B build-ninja -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-ninja -j 4
```

Ninja 是单配置生成器，用 `-DCMAKE_BUILD_TYPE=` 而不是 `--config`。
（本仓库主推 VS 生成器；Ninja 只是等价选择，未做额外回归。）

---

## 4. Linux 编译（GCC / Clang）

### 4.1 装工具链

```bash
# Debian / Ubuntu
sudo apt update
sudo apt install -y build-essential cmake

# CentOS / RHEL / Fedora
sudo dnf install -y gcc-c++ make cmake
```

`openpty()`（只有测试用到）在老版本 glibc（< 2.34）里位于 `libutil`，
`test/CMakeLists.txt` 会自动 `find_library(util)` 并按需链接；装好 `libc` 开发包即可，
一般不需要额外安装。

### 4.2 配置 + 编译

```bash
cd /path/to/stage
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"        # macOS 用 $(sysctl -n hw.ncpu)
```

单配置生成器（Makefiles / Ninja）必须用 `-DCMAKE_BUILD_TYPE=` 指定类型，
`Release`/`Debug`/`RelWithDebInfo` 任选；不指定时本工程默认按 `Release` 走。

### 4.3 跑测试

```bash
ctest --test-dir build --output-on-failure
```

（Makefiles/Ninja 下**不要**加 `-C Release`。）

### 4.4 安装（可选）

```bash
# 方式 A：配置时指定前缀，然后
sudo cmake --install build

# 方式 B：不改配置，安装时覆盖前缀
sudo cmake --install build --prefix /opt/af_stage
```

### 4.5 换编译器 / 构建目录

```bash
cmake -S . -B build-clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build build-clang -j"$(nproc)"
```

---

## 5. 运行测试的细节

| CTest 名称 | 说明 | Windows | Linux |
| --- | --- | --- | --- |
| `plc_serial` | HostLink FCS 校验、响应解析（纯计算，不开串口） | ✅ | ✅ |
| `plc_stage` | 构造参数校验、软限位、µm↔count 换算（不开串口） | ✅ | ✅ |
| `plc_pty` | 用 pty 仿真一台 PLC，跑 `moveTo` 全流程；超时 20s | ⏭ 自动跳过（退出码 0） | ✅ |

`test_plc_pty` 支持两个环境变量：

| 环境变量 | 作用 |
| --- | --- |
| `AF_PLC_TEST_PORT` | 非空则**不做 pty 模拟**，改为对真实串口做一次连通性冒烟测试；Windows 上填 `COM3`，Linux 上填 `/dev/ttyUSB0` |
| `AF_PLC_TEST_BAUD` | 真实串口波特率，默认 `9600` |

```bat
:: Windows：对真实串口（或 com0com 虚拟串口对）做冒烟测试
set AF_PLC_TEST_PORT=COM3
ctest --test-dir build -C Release -R plc_pty --output-on-failure
```

```bash
# Linux
AF_PLC_TEST_PORT=/dev/ttyUSB0 ctest --test-dir build -R plc_pty --output-on-failure
```

---

## 6. 安装产物与 `find_package` 使用

`-DCMAKE_INSTALL_PREFIX=<prefix>`（Windows 例：`D:/install/stage`）安装后得到：

```
<prefix>/include/af_stage/IStage.h
<prefix>/include/af_stage/PlcStage.h
<prefix>/include/af_stage/Plcserial.h   # PlcStage 的构造函数要 PLCSerial*，所以一并安装
<prefix>/lib/af_stage.lib              # Windows/MSVC；Linux/GCC 是 libaf_stage.a
<prefix>/lib/cmake/af_stage/af_stageConfig.cmake
<prefix>/lib/cmake/af_stage/af_stageConfigVersion.cmake
<prefix>/lib/cmake/af_stage/af_stageTargets.cmake
<prefix>/lib/cmake/af_stage/af_stageTargets-<config>.cmake
```

（RHEL 系或显式设置 `CMAKE_INSTALL_LIBDIR` 时，`lib` 可能变成 `lib64`。）

别的 CMake 工程这样用它：

```cmake
find_package(af_stage CONFIG REQUIRED)          # 需要 -DCMAKE_PREFIX_PATH=<prefix>
target_link_libraries(my_target PRIVATE af::af_stage)
```

```cpp
#include "IStage.h"       // 安装后头文件在 <prefix>/include/af_stage，已在 include path 里
#include "PlcStage.h"
#include "Plcserial.h"    // 需要 PLCSerial 的完整定义来构造 PlcStage
```

> **注意：`install` 目标只有在 CMakeLists.txt 里定义了 `install()` 规则时才存在。**
> 本仓库已提供（见 CMakeLists.txt 末尾「安装」段）。如果你删掉那段，
> `cmake --build . --target install` 会报 `MSB1009: 项目文件不存在。开关:install.vcxproj`。

---

## 7. 构建选项

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `AF_BUILD_TESTS` | `ON` | 是否构建 `test/` 下的 3 个测试并注册 CTest |
| `AF_ENABLE_WARNINGS` | `ON` | MSVC 加 `/W4`；GCC/Clang 加 `-Wall -Wextra -Wpedantic` |
| `AF_STAGE_INSTALL` | 本文件是工程入口时 `ON`，被 `include()` 进别的工程时 `OFF` | 是否生成 `install` 规则 |
| `AF_STAGE_DIR` | 自动探测（`CMakeLists.txt` 所在目录） | 源码目录，只在把本文件复制出去当独立工程时需要显式指定 |
| `CMAKE_INSTALL_PREFIX` | 平台默认 | 安装前缀 |

例：只要库、不要测试、也不要安装规则：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DAF_BUILD_TESTS=OFF -DAF_STAGE_INSTALL=OFF
cmake --build build -j"$(nproc)"
```

---

## 8. 把 stage 并进其它工程

`CMakeLists.txt` 同时兼容「独立工程」和「被引入」两种形态（判定依据是
`CMAKE_PROJECT_NAME` 是否已有值）：

```cmake
# 对方工程的 CMakeLists.txt
cmake_minimum_required(VERSION 3.16)
project(your_project LANGUAGES CXX)

include("/abs/path/to/stage/CMakeLists.txt")   # 注意：此时不会重复 project()/enable_testing()
target_link_libraries(your_target PRIVATE af_stage)   # 或 af::af_stage
```

也可以把它复制成独立工程，用 `-DAF_STAGE_DIR` 指回源码：

```bash
cp /abs/path/to/stage/CMakeLists.txt /tmp/af_stage_src/CMakeLists.txt
cmake -S /tmp/af_stage_src -B /tmp/af_stage_src/build -DAF_STAGE_DIR=/abs/path/to/stage
```

被引入时 `AF_STAGE_INSTALL` 默认为 `OFF`，不会污染外层工程的安装清单；
需要时显式加 `-DAF_STAGE_INSTALL=ON`。

---

## 9. 代码示例

### 9.1 连真机（PLC + 串口）

```cpp
#include <cstdio>
#include <exception>

#include "PlcStage.h"
#include "Plcserial.h"

int main()
{
#if defined(_WIN32)
    const char* port = "COM3";          // Windows 串口名
#else
    const char* port = "/dev/ttyUSB0";  // Linux 串口设备
#endif

    PLCSerial serial;
    serial.setPortName(port);
    serial.setBaudRate(9600);           // 帧格式固定 7 数据位 / 偶校验 / 2 停止位

    if (serial.SerialConnect() != 0) {
        std::fprintf(stderr, "打开串口失败: %s\n", port);
        return 1;
    }

    try {
        // countsPerMicron = 1 µm 对应的 PLC 计数（1.0 表示 1 count = 1 µm）
        PlcStage stage(&serial, /*motorIndex=*/1, /*countsPerMicron=*/1.0);

        stage.setSoftLimits(0.0, 1000.0);   // µm；与 PLC 侧硬限位取交集，只会更严
        stage.moveTo(125.0);                // 阻塞式绝对定位，返回即到位
        std::printf("position = %.3f um\n", stage.position());

        stage.moveRelative(-25.0);          // 相对移动
        stage.stop();                       // 停止本轴
        std::printf("position = %.3f um\n", stage.position());
    } catch (const std::exception& e) {
        // void 接口靠异常报错：invalid_argument / out_of_range / runtime_error
        std::fprintf(stderr, "定位失败: %s\n", e.what());
        serial.SerialDisConnect();
        return 2;
    }

    serial.SerialDisConnect();
    return 0;
}
```

要点：

- 一个 `PLCSerial` 可以驱动多根轴（`motorIndex` 1~4）。同一 `PLCSerial` 上的所有动作
  由内部链路锁串行化，多轴可以在不同线程里各自调用，不会串帧。
- **限位/零点**：`setSoftLimits()` / `resetPosition()` 都是软件侧修正，不会绕过 PLC 的硬件保护。
- **已知限制**（详见 `include/PlcStage.h` 头注释）：当前协议只实现了「运行状态」寄存器，
  没有位置寄存器可读，所以 `position()` 是软件计数；`moveTo()` 抛异常后位置仍是上次成功值，
  需要调用方做复位/回零。

### 9.2 纯离线（不接硬件）

```cpp
#include <memory>
#include "IStage.h"

int main()
{
    // SimulatedStage 只记录位置，适合做上层逻辑/算法联调
    std::unique_ptr<af::IStage> stage(new af::SimulatedStage(0.0));
    stage->moveTo(42.0);
    return stage->position() > 0.0 ? 0 : 1;
}
```

上层代码只依赖 `af::IStage`，真机与仿真可以互换；`SimulatedStage` 另外提供 `positionRef()`，
可以拿到内部原子位置供其它线程（例如图像 FV 采集）读取当前 z。

---

## 10. 平台差异速查

| 项目 | Windows (MSVC) | Linux (GCC/Clang) |
| --- | --- | --- |
| 串口默认名 | `COM1` | `/dev/ttyS1` |
| 串口 API | Win32 `CreateFile`/`DCB`/`ReadFile` | POSIX `open`/`termios`/`read` |
| 帧格式 | 7 数据位 + 偶校验 + 2 停止位（两端实现一致，均在 `SerialConnect()` 内设置） | 同左 |
| 静态库文件 | `af_stage.lib` | `libaf_stage.a` |
| 源文件编码 | 需 `/utf-8`（工程已加；源码含中文字面量） | 默认 UTF-8，无需额外开关 |
| pty 模拟测试 | 无 pty，`plc_pty` 自动跳过 | `openpty()` 可用（glibc < 2.34 需 `libutil`，已自动处理） |
| 命令 | `-G "Visual Studio 17 2022" -A x64` + `--config Release` | `-DCMAKE_BUILD_TYPE=Release` |

---

## 11. 常见问题（FAQ）

**Q1. `MSBUILD : error MSB1009: 项目文件不存在。开关:install.vcxproj`**
工程里没有 `install()` 规则，CMake 就不会生成 `INSTALL.vcxproj`。
本仓库已在 `CMakeLists.txt` 末尾提供安装规则；如果你是在改动之前配置的构建目录，
重新跑一次 `cmake -S . -B build ...` 让工程重新生成即可。
（顺带：此时 `-DCMAKE_INSTALL_PREFIX=...` 也是无效的，因为没有东西可装。）

**Q2. `Configuring incomplete, errors occurred!`**
说明配置阶段真的失败了，往上翻第一条 `CMake Error`。最常见的两种：

1. **构建目录里的生成器/编译器与本次不一致**（同一目录先后用过 VS、Ninja、MinGW）。
   删掉重建：`rmdir /s /q build`（或 `rm -rf build`），不要复用旧 `CMakeCache.txt`。
2. 找不到编译器（Linux 没装 `build-essential`/`gcc-c++`；Windows 没开 VS 生成器对应的架构）。

**Q3. MSVC 报 `C4819`，或中文字面量报 `C2001: 常量中有换行符`**
源码是 UTF-8（无 BOM）且含中文。工程里已给 `af_stage` 和三个测试加了 `/utf-8`；
如果你自己新建 target 来编译这些 `.cpp`，记得也加：

```cmake
target_compile_options(your_target PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
```

**Q4. `ctest` 说 “No tests were found”**
MSVC/VS 生成器是多配置的，必须带配置名：
`ctest --test-dir build -C Release --output-on-failure`。

**Q5. Release 下测试里的 `assert` 不生效**
测试 target 已通过 `af_enable_test_asserts()` 加 `/UNDEBUG`（GCC/Clang 是 `-UNDEBUG`），
所以 Release 下断言仍然有效；自建 target 需要自己加。

**Q6. Linux 链接报 `undefined reference to 'openpty'`**
老 glibc（< 2.34）的 `openpty` 在 `libutil`。`test/CMakeLists.txt` 已 `find_library(util)` 自动链接；
自建 target 时手动加 `-lutil` 即可。Windows 上不存在该问题（测试直接跳过）。

**Q7. Windows 上 `SerialConnect()` 返回非 0**
依次检查：端口名是否正确（`COM10` 及以上同样写 `COM10`）、串口是否被别的程序占用、
USB 转串口驱动是否装好、PLC 侧 HostLink 参数是否与 9600-7-E-2 一致。
可以先用 `AF_PLC_TEST_PORT=COMx` 跑 `test_plc_pty` 做连通性冒烟。

**Q8. 中文路径 / 中文用户目录下能编译吗？**
CMake + MSVC 一般可以，但为避免个别工具链（特别是 Makefile/Ninja + MinGW）在非 ASCII 路径上的
奇怪问题，建议源码和构建目录都用纯 ASCII 路径，例如 `D:\code\stage`、`build`。

---

## 12. 备注

- 本模块原本是 `server/stage`，从大仓库里抽出来可以单独编译；`CMakeLists.txt` 顶部注释里
  记录了它的三种使用形态（独立工程 / 复制成独立工程 / 被别的工程 `include()`）。
- 源码与文档使用 UTF-8 编码，换行符 LF（Windows 侧 git 若开启 `core.autocrlf` 也能正常编译）。
- 仓库目前未附带 `LICENSE` 文件，如需对外开源请自行补充。
