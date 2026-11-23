# 20261123 ZJH gw_comm 用例：报文编解码、握手（假 PLC 是用例里的 TCP 服务端，用 Qt Network）
gw_add_test(NAME tst_plc_codec SOURCES tst_plc_codec.cpp LIBS gw_comm)
gw_add_test(NAME tst_plc_agent SOURCES tst_plc_agent.cpp PlcTestServer.cpp PlcTestServer.h LIBS gw_comm Qt6::Network)
