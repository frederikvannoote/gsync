find_package(Qt6 COMPONENTS Test REQUIRED)

add_executable(test_googlesync
    test_googlesync.cpp
    ../googleauthenticator.h ../googleauthenticator.cpp
    ../googledrive.h ../googledrive.cpp
    ../googlefilelist.h ../googlefilelist.cpp
    ../googlesync.h ../googlesync.cpp
    ../googlefilesync.h ../googlefilesync.cpp
    ../googlefiledownload.h ../googlefiledownload.cpp
    ../fileanalyzerunnable.h ../fileanalyzerunnable.cpp
    ../googlesyncdata.h ../googlesyncdata.cpp
)

target_include_directories(test_googlesync PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../lib/src
)

target_link_libraries(test_googlesync PRIVATE
    gsync_lib
    Qt6::Test
    Qt6::Widgets
    Qt6::NetworkAuth
)

add_test(NAME test_googlesync COMMAND test_googlesync)
