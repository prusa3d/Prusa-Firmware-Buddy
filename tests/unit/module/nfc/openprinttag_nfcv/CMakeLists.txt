add_executable(openprinttag_nfcv_tests opt_nfcv_tests.cpp)
target_link_libraries(openprinttag_nfcv_tests openprinttag_nfcv log_dev_null)
# Fail instead of hanging on an infinite loop
add_catch_test(openprinttag_nfcv_tests PROPERTIES TIMEOUT 60)
