find_package(Threads REQUIRED)

# 轻量本地 C++17 Web 服务：直接链接单一共享后端 tengwangge_engines + tengwangge_core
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
