# 20261123 ZJH gw_comm：PLC 通讯（docs/05 第 2~4 节）：报文编解码、TCP 客户端、进程内假 PLC、握手
# 只依赖 gw_core（Qt Core）和 Winsock，不依赖界面、不依赖 Qt Network
add_library(gw_comm STATIC
    src/PlcAgent.cpp
    src/PlcCodec.cpp
    src/PlcLink.cpp
)
gw_set_target_defaults(gw_comm)
target_include_directories(gw_comm PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_comm PUBLIC gw_core)
# 20261123 ZJH Windows 套接字
if(WIN32)
    target_link_libraries(gw_comm PRIVATE ws2_32)
endif()
