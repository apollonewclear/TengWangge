# 无 GUI 依赖的真实 C++17 核心引擎静态库（直接复用现有 8 大模块引擎源码，不重复造轮子）
add_library(tengwangge_engines STATIC
    ${PROJECT_SOURCE_DIR}/src/tools/compare/compare_engine.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_engine.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_shell_fs.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_sql_ops.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_config_ops.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_plan_io.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_verify.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/core_analyze_high/launch.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/core_analyze_high/triage.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/filter_unique_high/term_list.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/filter_unique_high/bounded_tree.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/param_check_high/byte_store.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/param_check_high/notation.cpp
)
target_include_directories(tengwangge_engines PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tengwangge_engines PUBLIC tengwangge_core Qt5::Core)
tw_apply_warnings(tengwangge_engines)

find_package(Threads REQUIRED)

add_executable(TengWanggeWebServer
    http_server.h
    http_server.cpp
    api_router.h
    api_router.cpp
    main.cpp
)
target_include_directories(TengWanggeWebServer PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(TengWanggeWebServer PRIVATE
    tengwangge_core
    tengwangge_engines
    Qt5::Core
    Threads::Threads
)
tw_apply_warnings(TengWanggeWebServer)

install(TARGETS TengWanggeWebServer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
