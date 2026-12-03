# InkFollowPoint: the time table reader and the decoder of the phone's 16-byte state, on valid and on damaged
# input. Built with the address and undefined-behaviour sanitizers: both read bytes that someone else made.
add_executable(FollowTableTest
  FollowTableTest.cpp
  ${REPO_ROOT}/lib/FollowAlong/src/FollowTimeTable.cpp
  ${REPO_ROOT}/lib/FollowAlong/src/FollowState.cpp
)

target_compile_definitions(FollowTableTest PRIVATE INKFOLLOWPOINT=1)

target_include_directories(FollowTableTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/FollowAlong/include
)

if(NOT MSVC)
  target_compile_options(FollowTableTest PRIVATE
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
    -g
  )
  target_link_options(FollowTableTest PRIVATE -fsanitize=address,undefined)
endif()

target_link_libraries(FollowTableTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(FollowTableTest)
