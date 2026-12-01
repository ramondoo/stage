################################################################################
# CMakeListsAlone.txt —— 让 server/stage 脱离仓库其它代码单独编译
#
# 正常情况下 stage 走 server/stage/CMakeLists.txt，依赖仓库根 CMakeLists.txt 里的
# af_enable_warnings() / af_enable_test_asserts() 以及 PARENT_SCOPE 变量汇总约定。
# 本文件把这些都自带一份，只编译 server/stage 自己（source/ + include/ + test/）。
#
# 依赖：CMake >= 3.16、C++17 编译器、Threads。
#       不需要 protobuf / gRPC / Alignment SDK / 仓库其它模块。
#
# ---- 用法一（推荐，零拷贝：建一个 3 行的空工程 include 本文件）----
#   mkdir -p /tmp/af_stage_alone
#   cat > /tmp/af_stage_alone/CMakeLists.txt <<'EOF'
#   cmake_minimum_required(VERSION 3.16)
#   project(af_stage_alone LANGUAGES CXX)
#   include("/绝对路径/server/stage/CMakeListsAlone.txt")
#   EOF
#   cmake -S /tmp/af_stage_alone -B /tmp/af_stage_alone/build
#   cmake --build /tmp/af_stage_alone/build -j
#   ctest --test-dir /tmp/af_stage_alone/build --output-on-failure
#
#   注意：CMake 要求 cmake_minimum_required()/project() 必须直接写在顶层
#   CMakeLists.txt 里（不能只靠 include），所以上面那两行不能省。
#
# ---- 用法二（当成一个独立工程：复制出去，用 -DAF_STAGE_DIR 指回源码）----
#   mkdir -p /tmp/af_stage_src && cp server/stage/CMakeListsAlone.txt /tmp/af_stage_src/CMakeLists.txt
#   cmake -S /tmp/af_stage_src -B /tmp/af_stage_src/build \
#         -DAF_STAGE_DIR=/绝对路径/server/stage
#   cmake --build /tmp/af_stage_src/build -j
#
# ---- 用法三（把 stage 并进别的工程）----
#   在对方工程的 CMakeLists.txt 里：
#       include("/绝对路径/server/stage/CMakeListsAlone.txt")
#       target_link_libraries(your_target PRIVATE af_stage)
#
# 可选项：
#   -DAF_BUILD_TESTS=ON|OFF      是否构建 test/ 下的 3 个测试（默认 ON）
#   -DAF_ENABLE_WARNINGS=ON|OFF  是否加 -Wall -Wextra -Wpedantic（默认 ON）
#   -DAF_STAGE_DIR=<path>        源码目录，仅在用法二/三且自动探测失败时需要
#   -DAF_STAGE_INSTALL=ON|OFF    是否生成 install 目标（默认：本文件是工程入口时 ON，
#                                被别人 include/并进其它工程时 OFF）
#
# ---- 安装（只有定义了 install() 规则，--target install 才存在）----
#   cmake -S . -B build -DCMAKE_INSTALL_PREFIX=D:/install/stage
#   cmake --build build --config Release --target install -j 4
# 装出来的目录结构：
#   <prefix>/include/af_stage/{IStage.h,PlcStage.h,...}
#   <prefix>/lib/af_stage.lib          (MSVC；gcc/clang 是 libaf_stage.a)
#   <prefix>/lib/cmake/af_stage/*.cmake
# 之后使用方可以 find_package(af_stage CONFIG REQUIRED) + af::af_stage。
#
# 编码：本模块源码是 UTF-8（无 BOM）且含中文注释/中文字符串字面量。
#       MSVC 默认按系统代码页（如 936/GBK）解析，会报 C4819 并把中文字面量
#       解析成 "常量中有换行符"(C2001)，因此下面给 MSVC 显式加了 /utf-8。
################################################################################

cmake_minimum_required(VERSION 3.16)

# 只有本文件是"工程入口"时才 project()；被已有工程 include 时不再重复声明。
# （用 CMAKE_PROJECT_NAME 判断：它只在 project() 之后才有值，
#   而 include() 场景下 CMAKE_SOURCE_DIR/CURRENT_SOURCE_DIR 可能尚未就绪）
if(NOT CMAKE_PROJECT_NAME)
    project(af_stage_standalone VERSION 1.0.0 LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
    # 记录"本文件自己开了 project()"，下面安装规则据此决定默认值
    set(AF_STAGE_TOP_LEVEL ON)
    set(AF_STAGE_VERSION "${PROJECT_VERSION}")
else()
    set(AF_STAGE_TOP_LEVEL OFF)
endif()

if(NOT AF_STAGE_VERSION)
    set(AF_STAGE_VERSION "1.0.0")
endif()

# ---------------- 定位源码目录 ----------------
# include() 方式下 CMAKE_CURRENT_LIST_DIR 就是本文件所在目录（= server/stage），
# 自动可用；复制成独立工程或并进其它工程时用 -DAF_STAGE_DIR=... 指定。
set(AF_STAGE_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE PATH "server/stage 源码目录")
if(NOT EXISTS "${AF_STAGE_DIR}/include/IStage.h")
    message(FATAL_ERROR
        "AF_STAGE_DIR 看起来不是 server/stage 目录：'${AF_STAGE_DIR}'\n"
        "（那里没有 include/IStage.h）\n"
        "请显式指定源码目录，例如：\n"
        "  cmake -S <本文件所在目录> -B <build> "
        "-DAF_STAGE_DIR=/绝对路径/server/stage")
endif()

# ---------------- 编译选项 ----------------
option(AF_BUILD_TESTS "构建 stage 的 CTest 测试" ON)
option(AF_ENABLE_WARNINGS "启用 -Wall/-Wextra/-Wpedantic" ON)

find_package(Threads REQUIRED)

# 安装目录约定（install(TARGETS)/INSTALL_INTERFACE 里要用到，所以提前引入）
include(GNUInstallDirs)

# 与仓库根 CMakeLists.txt 中的实现保持一致；
# 若已被 include 进定义过这两个函数的工程，则复用对方的。
if(NOT COMMAND af_enable_warnings)
    function(af_enable_warnings target)
        if(NOT AF_ENABLE_WARNINGS)
            return()
        endif()
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endfunction()
endif()

if(NOT COMMAND af_enable_test_asserts)
    # 测试里的 assert 在 Release(NDEBUG) 下会被移除，这里显式恢复；
    # 同时给 MSVC 加 /utf-8：测试源码同样含中文注释/字面量。
    function(af_enable_test_asserts target)
        if(MSVC)
            target_compile_options(${target} PRIVATE /UNDEBUG /utf-8)
        else()
            target_compile_options(${target} PRIVATE -UNDEBUG)
        endif()
        af_enable_warnings(${target})
    endfunction()
endif()

# ---------------- 库目标 af_stage ----------------
# 用 GLOB 而不是手写源文件列表：本模块增删 .cpp 时不必同步这个文件；
# CONFIGURE_DEPENDS 让 CMake 在构建前重新扫描目录。
file(GLOB AF_STAGE_SOURCES CONFIGURE_DEPENDS
    "${AF_STAGE_DIR}/source/*.cpp"
    "${AF_STAGE_DIR}/source/*.h")

if(NOT TARGET af_stage)
    add_library(af_stage STATIC ${AF_STAGE_SOURCES})
    af_enable_warnings(af_stage)
    # 源码是 UTF-8：MSVC 必须按 UTF-8 解析，否则 GBK 代码页下 C4819 + C2001
    # （用生成器表达式，非 MSVC 编译器上展开为空，不影响 gcc/clang）
    target_compile_options(af_stage PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_include_directories(af_stage
        # 构建树里用源码目录；安装后（被 find_package 找到时）用 <prefix>/include/af_stage。
        # 必须用生成器表达式，否则 install(EXPORT) 会因为出现源码绝对路径而报错：
        #   Target "af_stage" INTERFACE_INCLUDE_DIRECTORIES property contains path
        #   ".../include" which is prefixed in the source directory.
        PUBLIC
            $<BUILD_INTERFACE:${AF_STAGE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/af_stage>
        PRIVATE
            $<BUILD_INTERFACE:${AF_STAGE_DIR}/source>)
    # 无论外层工程的 CMAKE_CXX_STANDARD 是多少，这个目标都按 C++17 编译
    target_compile_features(af_stage PUBLIC cxx_std_17)
    set_target_properties(af_stage PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(af_stage PUBLIC Threads::Threads)
    # 便于使用方（以及本工程内部）统一用带命名空间的写法
    add_library(af::af_stage ALIAS af_stage)
else()
    message(STATUS "af_stage 目标已存在，跳过重复定义")
endif()

# ---------------- 测试 ----------------
# test/CMakeLists.txt 只依赖 af_stage 目标与 af_enable_test_asserts()，
# 不依赖仓库根的 PARENT_SCOPE 变量汇总，所以可以单独引入。
if(AF_BUILD_TESTS)
    enable_testing()
    add_subdirectory("${AF_STAGE_DIR}/test" "${CMAKE_BINARY_DIR}/stage_test")
endif()

# ---------------- 安装 ----------------
# 说明：CMake 只有在工程里定义了至少一条 install() 规则时才会生成 install 目标
# （VS 生成器是 INSTALL.vcxproj，Makefile/Ninja 是 install）。
# 没有这一段时 `cmake --build . --target install` 会直接报
#   MSBUILD : error MSB1009: 项目文件不存在。开关:install.vcxproj
# 默认值：本文件自己 project() 时 ON，被别人 include/并进其它工程时 OFF
# （避免污染外层工程的安装清单），需要时用 -DAF_STAGE_INSTALL=ON 打开。
option(AF_STAGE_INSTALL "为 af_stage 生成 install 规则" ${AF_STAGE_TOP_LEVEL})

if(AF_STAGE_INSTALL)
    include(CMakePackageConfigHelpers)

    # 公开头文件同样用 GLOB，增删头文件不必改这里。
    # Plcserial.h 虽然放在 source/，但 PlcStage 的构造函数签名要 PLCSerial*，
    # 使用方必须能看到 PLCSerial 的完整定义才能创建轴对象，所以一并安装。
    file(GLOB AF_STAGE_PUBLIC_HEADERS CONFIGURE_DEPENDS
        "${AF_STAGE_DIR}/include/*.h")
    list(APPEND AF_STAGE_PUBLIC_HEADERS "${AF_STAGE_DIR}/source/Plcserial.h")

    install(TARGETS af_stage EXPORT af_stageTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"       # 静态库 .lib/.a
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"       # 动态库（当前是 STATIC，占位）
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")      # DLL / .pdb 需要的目标（占位）

    install(FILES ${AF_STAGE_PUBLIC_HEADERS}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/af_stage")

    # 导出目标：使用方 include(af_stageTargets.cmake) 后得到 af::af_stage
    set(AF_STAGE_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/af_stage")
    install(EXPORT af_stageTargets
        NAMESPACE af::
        DESTINATION "${AF_STAGE_CMAKE_DIR}")

    # find_package(af_stage CONFIG REQUIRED) 用的配置文件 + 版本文件
    configure_package_config_file(
        "${AF_STAGE_DIR}/cmake/af_stageConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/af_stageConfig.cmake"
        INSTALL_DESTINATION "${AF_STAGE_CMAKE_DIR}")
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/af_stageConfigVersion.cmake"
        VERSION "${AF_STAGE_VERSION}"
        COMPATIBILITY SameMajorVersion)
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/af_stageConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/af_stageConfigVersion.cmake"
        DESTINATION "${AF_STAGE_CMAKE_DIR}")
endif()

message(STATUS "af_stage: 源码=${AF_STAGE_DIR} 测试=${AF_BUILD_TESTS} 警告=${AF_ENABLE_WARNINGS} 安装=${AF_STAGE_INSTALL}")

