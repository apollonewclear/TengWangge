# 滕王阁单一共享 C++17 业务引擎层（零 QtWidgets / 零 GUI 依赖）
# 由「Qt 5.15 原生桌面前端」与「Vue 3 轻量 Web 服务后端」共同链接，编译一次、双端共用。
add_library(tengwangge_engines STATIC
    ${PROJECT_SOURCE_DIR}/src/tools/compare/compare_engine.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/compare/compare_engine.h
    ${PROJECT_SOURCE_DIR}/src/tools/compare/remote_compare.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/compare/remote_compare.h
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_engine.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_engine.h
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_engine_internal.h
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_shell_fs.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_sql_ops.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_config_ops.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_plan_io.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/deploy/deploy_verify.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/core_analyze_high/launch.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/core_analyze_high/launch.h
    ${PROJECT_SOURCE_DIR}/src/tools/core_analyze_high/triage.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/core_analyze_high/triage.h
    ${PROJECT_SOURCE_DIR}/src/tools/filter_unique_high/term_list.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/filter_unique_high/term_list.h
    ${PROJECT_SOURCE_DIR}/src/tools/filter_unique_high/bounded_tree.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/filter_unique_high/bounded_tree.h
    ${PROJECT_SOURCE_DIR}/src/tools/param_check_high/byte_store.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/param_check_high/byte_store.h
    ${PROJECT_SOURCE_DIR}/src/tools/param_check_high/notation.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/param_check_high/notation.h
)
target_include_directories(tengwangge_engines PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tengwangge_engines PUBLIC tengwangge_core Qt5::Core)
tw_apply_warnings(tengwangge_engines)
