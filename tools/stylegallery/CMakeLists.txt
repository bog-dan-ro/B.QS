qt_add_executable(bqs-style-gallery
    main.cpp
)

target_link_libraries(bqs-style-gallery
    PRIVATE
        BQS::Style
        Qt6::Widgets
)
