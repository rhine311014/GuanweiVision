# 20261119 ZJH 各期验收用例（docs/02、docs/03 的“验收”）
# 20261119 ZJH 强杀用例的辅助程序：边改边存，等着被杀
add_executable(gw_edit_helper edit_helper.cpp)
gw_set_target_defaults(gw_edit_helper)
target_link_libraries(gw_edit_helper PRIVATE gw_core)

gw_add_test(NAME tst_p0_acceptance SOURCES tst_p0_acceptance.cpp LIBS gw_core gw_tools)
add_dependencies(tst_p0_acceptance gw-cli gw_edit_helper)
set_tests_properties(tst_p0_acceptance PROPERTIES TIMEOUT 900)  # 20261119 ZJH 1000 拍加强杀 20 次，给足时间
