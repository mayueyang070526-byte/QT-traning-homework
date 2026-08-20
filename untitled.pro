QT += widgets sql multimedia

CONFIG += c++17

# ============================================================
# Compiler check: This project uses MSVC-compiled ONNX Runtime and OpenCV.
# MinGW cannot link MSVC .lib files (C++ ABI incompatible).
# MSVC2022 kit is required.
# ============================================================
mingw {
    error("$$escape_expand(\\n)===== MSVC2022 Required =====$$escape_expand(\\n)$$escape_expand(\\n)This project depends on MSVC-compiled ONNX Runtime and OpenCV libraries.$$escape_expand(\\n)MinGW cannot link MSVC .lib files (C++ ABI incompatible).$$escape_expand(\\n)$$escape_expand(\\n)How to fix:$$escape_expand(\\n)  1. Click Projects icon on the left sidebar in Qt Creator$$escape_expand(\\n)  2. Select 'Desktop Qt 6.10.3 MSVC2022 64bit' kit$$escape_expand(\\n)  3. Build > Clean All$$escape_expand(\\n)  4. Build > Run qmake$$escape_expand(\\n)  5. Build > Rebuild All$$escape_expand(\\n)")
}
contains(QMAKE_CXX, ".*g\\+\\..*") {
    error("$$escape_expand(\\n)===== MinGW detected, MSVC2022 required =====$$escape_expand(\\n)$$escape_expand(\\n)Current compiler: $$QMAKE_CXX$$escape_expand(\\n)$$escape_expand(\\n)How to fix:$$escape_expand(\\n)  1. Click Projects icon on the left sidebar in Qt Creator$$escape_expand(\\n)  2. Select 'Desktop Qt 6.10.3 MSVC2022 64bit' kit$$escape_expand(\\n)  3. Build > Clean All$$escape_expand(\\n)  4. Build > Run qmake$$escape_expand(\\n)  5. Build > Rebuild All$$escape_expand(\\n)")
}

# 启用大资源支持（facenet.onnx 约 90MB，需要 resources_big 避免单文件过大）
CONFIG += resources_big

# You can make code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    userdao.cpp \
    cameramanager.cpp \
    faceauthworker.cpp \
    logincontroller.cpp \
    logindashboard.cpp \
    behaviorcaptcha.cpp \
    riskmodel.cpp

HEADERS += \
    mainwindow.h \
    userdao.h \
    cameramanager.h \
    faceauthworker.h \
    logincontroller.h \
    logindashboard.h \
    behaviorcaptcha.h \
    riskmodel.h

FORMS += \
    mainwindow.ui

# Qt 资源文件：内嵌 facenet.onnx 模型和 Haar 分类器 XML
RESOURCES += \
    resources.qrc

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

# ---- OpenCV 配置 ----
# 预编译 OpenCV 为 MSVC 版本(vc16)，需使用 Qt 6.10.3 MSVC2022 64-bit 套件构建。
# MinGW 无法链接 MSVC 版 OpenCV（C++ 符号修饰 ABI 不一致）；
# 若必须用 MinGW，请自行用 MinGW 编译 OpenCV 后修改下方库路径。
#
# 注意：DLL 复制不在 .pro 中执行（QMAKE_POST_LINK 的 copy 命令
#       无法正确处理包含中文字符的路径），改由 build_msvc.ps1 脚本完成。
OPENCV_DIR = C:/Users/14004/Downloads/opencv/build
INCLUDEPATH += $$OPENCV_DIR/include
win32 {
    CONFIG(debug, debug|release) {
        LIBS += -L$$OPENCV_DIR/x64/vc16/lib -lopencv_world4120d
    } else {
        LIBS += -L$$OPENCV_DIR/x64/vc16/lib -lopencv_world4120
    }
}

# ---- ONNX Runtime 配置 ----
# ONNX Runtime 头文件已复制到工程目录内 (3rdparty/onnxruntime/include/)，
# 确保 Qt Creator 代码模型 (clangd) 和编译器都能找到头文件，
# 避免外部路径在 compile_commands.json 中丢失的问题。
#
# 导入库 onnxruntime.lib 由 onnxruntime.dll 生成，同时备份于
# 3rdparty/onnxruntime/lib/。链接时引用纯 ASCII 路径（ORT_DIR），
# 避免工程路径中的中文（如 "QT实训"）在 Makefile 编码转换时被破坏。
# （ONNX Runtime 仅导出 OrtGetApiBase 与 CPU EP 注册函数，
#   其余 API 通过 OrtApi 结构体访问，故导入库仅含两个符号。）
ORT_DIR = C:/Users/14004/Downloads/onnxruntime/onnxruntime-win-x64-1.28.0
INCLUDEPATH += $$PWD/3rdparty/onnxruntime/include
win32 {
    # Use full path to .lib file (avoids LNK1104 when qmake can't resolve -l flag)
    LIBS += $$ORT_DIR/lib/onnxruntime.lib
}

# ---- Windows SDK 配置 ----
# Windows SDK 安装在非标准位置 (D:\Windows Kits\10\)，
# vcvars64.bat 未能自动将 SDK 库路径加入 LIB 环境变量，
# 导致链接器找不到 shell32.lib 等系统库 (LNK1104)。
# 在此手动添加 SDK 的 lib/include/bin 路径。
WIN_SDK = D:/Windows Kits/10
WIN_SDK_VER = 10.0.26100.0
win32 {
    # SDK 库路径（链接器搜索 shell32.lib, kernel32.lib, ucrt.lib 等）
    LIBS += -L$$quote($$WIN_SDK/Lib/$$WIN_SDK_VER/um/x64)
    LIBS += -L$$quote($$WIN_SDK/Lib/$$WIN_SDK_VER/ucrt/x64)
    # SDK 头文件路径
    INCLUDEPATH += $$quote($$WIN_SDK/Include/$$WIN_SDK_VER/um)
    INCLUDEPATH += $$quote($$WIN_SDK/Include/$$WIN_SDK_VER/ucrt)
    INCLUDEPATH += $$quote($$WIN_SDK/Include/$$WIN_SDK_VER/shared)
    INCLUDEPATH += $$quote($$WIN_SDK/Include/$$WIN_SDK_VER/winrt)
    # 资源编译器 rc.exe 路径（编译 resources_big 需要）
    QMAKE_RC = $$quote($$WIN_SDK/bin/$$WIN_SDK_VER/x64/rc.exe)
}
