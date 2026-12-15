# 外部开源组件集成库（MIT 协议）：
# 1. md4c：CommonMark + GFM 高速 C99 Markdown 解析与 HTML 渲染引擎
# 2. qsourcehighliter：多语言零正则语法高亮引擎（Bash / Python / SQL / INI / JSON / XML / C++ 等）
# 3. qtwaitingspinner：矢量平滑旋转微加载动画组件

add_library(tw_third_party STATIC
    md4c/md4c.c
    md4c/md4c.h
    md4c/md4c-html.c
    md4c/md4c-html.h
    md4c/entity.c
    md4c/entity.h
    qsourcehighliter/languagedata.cpp
    qsourcehighliter/languagedata.h
    qsourcehighliter/qsourcehighliter.cpp
    qsourcehighliter/qsourcehighliter.h
    qsourcehighliter/qsourcehighliterthemes.cpp
    qsourcehighliter/qsourcehighliterthemes.h
    qtwaitingspinner/waitingspinnerwidget.cpp
    qtwaitingspinner/waitingspinnerwidget.h
)

set_target_properties(tw_third_party PROPERTIES
    C_STANDARD 99
    CXX_STANDARD 17
)

target_include_directories(tw_third_party SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/md4c
    ${CMAKE_CURRENT_SOURCE_DIR}/qsourcehighliter
    ${CMAKE_CURRENT_SOURCE_DIR}/qtwaitingspinner
)

target_link_libraries(tw_third_party PUBLIC Qt5::Core Qt5::Gui Qt5::Widgets)
