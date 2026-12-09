add_library(tengwangge_shell STATIC
    ai_copilot_panel.cpp
    ai_copilot_panel.h
    elided_label.cpp
    elided_label.h
    frozen_views.cpp
    frozen_views.h
    i_tool.h
    icon_factory.cpp
    icon_factory.h
    log_panel.cpp
    log_panel.h
    main_window.cpp
    main_window.h
    markdown_renderer.cpp
    markdown_renderer.h
    page_chrome.cpp
    page_chrome.h
    quick_launcher.cpp
    quick_launcher.h
    status_strip.cpp
    status_strip.h
    theme.cpp
    theme.h
    tool_host.cpp
    tool_host.h
    tool_hub_view.cpp
    tool_hub_view.h
    tool_rail.cpp
    tool_rail.h
    tool_registry.cpp
    tool_registry.h
    tool_view.cpp
    tool_view.h
    tengwangge_shell.qrc
)

target_include_directories(tengwangge_shell PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(tengwangge_shell PUBLIC tengwangge_core tw_third_party Qt5::Widgets Qt5::Network)
if(TARGET Qt5::Svg)
    target_link_libraries(tengwangge_shell PUBLIC Qt5::Svg)
endif()
tw_apply_warnings(tengwangge_shell)
