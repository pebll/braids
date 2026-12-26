# Tests
#
# Unit tests for utility functions with self-contained logic, built as small
# executables linking libncutil and run by ctest (via ./make.sh tests).

# Test macro add_unit_test
macro(add_unit_test testname)
  add_executable(${testname} ${testname}.cpp)

  # Headers
  target_include_directories(${testname} PRIVATE "../lib/common/src")
  target_include_directories(${testname} PRIVATE "../lib/ncutil/src")

  # Compiler flags
  set_target_properties(${testname} PROPERTIES COMPILE_FLAGS
                        "-Wall -Wextra -Wpedantic -Wshadow -Wpointer-arith \
                         -Wcast-qual -Wno-missing-braces -Wswitch-default \
                         -Wunreachable-code -Wundef -Wuninitialized \
                         -Wcast-align")

  # Linking
  target_link_libraries(${testname} PUBLIC ncutil)

  # Common
  target_common_config(${testname})

  # Test registration. The timeout ensures a hang in a tested function fails
  # the test run, rather than blocking it indefinitely.
  add_test(NAME ${testname} COMMAND ${testname})
  set_tests_properties(${testname} PROPERTIES TIMEOUT 60)
endmacro()

# Unit tests
add_unit_test(test001)
add_unit_test(test002)
add_unit_test(test003)

# Go unit tests for the Matrix protocol
if(HAS_MATRIX)
  add_test(NAME mxchat_go
           COMMAND go test -tags goolm -modcacherw -buildvcs=false ./...
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../lib/mxchat/go)
  set_tests_properties(mxchat_go PROPERTIES TIMEOUT 600)
endif()

# Go unit tests for WhatsApp and Signal (Signal links libsignal)
if(HAS_WHATSAPP)
  add_test(NAME wmchat_go
           COMMAND go test -modcacherw -buildvcs=false .
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../lib/wmchat/go)
  set_tests_properties(wmchat_go PROPERTIES TIMEOUT 600)
endif()
if(HAS_SIGNAL AND LIBSIGNAL_TEST_DIR)
  add_test(NAME sgchat_go
           COMMAND ${CMAKE_COMMAND} -E env LIBRARY_PATH=${LIBSIGNAL_TEST_DIR}
                   go test -modcacherw -buildvcs=false .
           WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../lib/sgchat/go)
  set_tests_properties(sgchat_go PROPERTIES TIMEOUT 600)
endif()

# braidsd core tests (Dummy protocol, over stdio and the unix socket)
find_package(Python3 COMPONENTS Interpreter)
if(HAS_DUMMY AND Python3_FOUND)
  add_test(NAME braidsd_dummy
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_dummy.py
                   --braidsd $<TARGET_FILE:braidsd>)
  set_tests_properties(braidsd_dummy PROPERTIES TIMEOUT 120)
  add_test(NAME braidsd_dummy_socket
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_dummy.py
                   --braidsd $<TARGET_FILE:braidsd> --socket)
  set_tests_properties(braidsd_dummy_socket PROPERTIES TIMEOUT 120)
  add_test(NAME braidsd_socket
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_socket.py
                   --braidsd $<TARGET_FILE:braidsd>)
  set_tests_properties(braidsd_socket PROPERTIES TIMEOUT 120)
  add_test(NAME braids_cli
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_cli.py
                   --braidsd $<TARGET_FILE:braidsd>
                   --cli ${CMAKE_CURRENT_SOURCE_DIR}/../utils/braids-cli)
  set_tests_properties(braids_cli PROPERTIES TIMEOUT 120)
endif()

# braidsd Matrix integration test, needs lib/mxchat/test/homeserver.sh running
# (skipped otherwise)
if(HAS_MATRIX AND Python3_FOUND)
  add_test(NAME braidsd_matrix
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_matrix.py
                   --braidsd $<TARGET_FILE:braidsd>
                   --peer-src ${CMAKE_CURRENT_SOURCE_DIR}/../lib/mxchat/test/peer)
  set_tests_properties(braidsd_matrix PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77)
  # device verification, recovery key prompt, "can't be unlocked" messages
  add_test(NAME braidsd_matrix_security
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_matrix_security.py
                   --braidsd $<TARGET_FILE:braidsd>
                   --peer-src ${CMAKE_CURRENT_SOURCE_DIR}/../lib/mxchat/test/peer)
  set_tests_properties(braidsd_matrix_security PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
  # mute, archive, mark unread and pinned messages shared with other clients
  add_test(NAME braidsd_matrix_chatsync
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/braidsd/test_matrix_chatsync.py
                   --braidsd $<TARGET_FILE:braidsd>
                   --peer-src ${CMAKE_CURRENT_SOURCE_DIR}/../lib/mxchat/test/peer)
  set_tests_properties(braidsd_matrix_chatsync PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
endif()
