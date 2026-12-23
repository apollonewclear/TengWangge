# 外部开源组件集成库（MIT 协议）：
# qsourcehighliter：多语言零正则语法高亮引擎（Bash / Python / SQL / INI / JSON / XML / C++ 等）

add_library(tw_third_party STATIC
    qsourcehighliter/languagedata.cpp
    qsourcehighliter/languagedata.h
    qsourcehighliter/qsourcehighliter.cpp
    qsourcehighliter/qsourcehighliter.h
    qsourcehighliter/qsourcehighliterthemes.cpp
    qsourcehighliter/qsourcehighliterthemes.h
)

set_target_properties(tw_third_party PROPERTIES
    CXX_STANDARD 17
)

target_include_directories(tw_third_party SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/qsourcehighliter
)

target_link_libraries(tw_third_party PUBLIC Qt5::Core Qt5::Gui Qt5::Widgets)
