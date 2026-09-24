qt_add_executable(tst_shellservices
    tst_shellservices.cpp
)

target_include_directories(tst_shellservices
    PRIVATE
        ${PROJECT_SOURCE_DIR}
)

target_link_libraries(tst_shellservices
    PRIVATE
        BQS::Shell
        BQS::Wm
        Qt6::Test
)

add_test(
    NAME shellservices
    COMMAND dbus-run-session -- $<TARGET_FILE:tst_shellservices>
)
set_tests_properties(shellservices PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
