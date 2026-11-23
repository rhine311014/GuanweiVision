# 20261119 ZJH 工程开关和固定的第三方版本
# 第三方版本固定在这里，升级时只改这一处并记入 DEVLOG

# 20261119 ZJH Qt 固定版本：规格要求 6.12 LTS
set(GW_QT_VERSION "6.12.0" CACHE STRING "Pinned Qt version")
# 20261119 ZJH HALCON 固定主版本（只比较 年.月，补丁版本不限）
set(GW_HALCON_VERSION "26.05" CACHE STRING "Pinned HALCON version (YY.MM)")

# 20261119 ZJH 版本不符时是否只告警不报错（临时在别的机器上试编译用，正式构建保持 OFF）
option(GW_ALLOW_VERSION_MISMATCH "Warn instead of fail on Qt/HALCON version mismatch" OFF)
# 20261119 ZJH 是否构建测试
option(GW_BUILD_TESTS "Build unit tests" ON)
# 20261119 ZJH HALCON 开关：AUTO=找到就用，ON=必须有，OFF=不用（没有 HALCON 时 P1 工具不构建）
set(GW_WITH_HALCON "AUTO" CACHE STRING "Build HALCON units: AUTO/ON/OFF")
set_property(CACHE GW_WITH_HALCON PROPERTY STRINGS AUTO ON OFF)
# 20261123 ZJH 海康相机支持：AUTO 找到 MVS 开发包头文件就带上（只用头文件，运行时才加载 MvCameraControl.dll）
set(GW_WITH_HIK "AUTO" CACHE STRING "Build Hikvision camera support: AUTO/ON/OFF")
set_property(CACHE GW_WITH_HIK PROPERTY STRINGS AUTO ON OFF)
