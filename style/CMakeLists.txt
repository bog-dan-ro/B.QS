qt_add_library(bqsstyle STATIC
    src/BQSStyle.cpp
    include/bqs/style/BQSStyle.hpp
)
add_library(BQS::Style ALIAS bqsstyle)

set_target_properties(bqsstyle PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(bqsstyle
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(bqsstyle
    PUBLIC
        Qt6::Widgets
)

target_compile_features(bqsstyle PUBLIC cxx_std_23)

qt_add_plugin(BQSStylePlugin
    CLASS_NAME BQSStylePlugin
    plugin/BQSStylePlugin.cpp
    plugin/BQSStylePlugin.hpp
    plugin/bqsstyle.json
)

target_link_libraries(BQSStylePlugin
    PRIVATE
        BQS::Style
        Qt6::Widgets
)

set_target_properties(BQSStylePlugin PROPERTIES
    OUTPUT_NAME bqsstyle
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/styles"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/styles"
)

install(TARGETS BQSStylePlugin
    LIBRARY DESTINATION "${BQS_QT_PLUGIN_INSTALL_DIR}/styles"
    RUNTIME DESTINATION "${BQS_QT_PLUGIN_INSTALL_DIR}/styles"
)
