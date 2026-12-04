#pragma once

#include "shell/i_tool.h"

namespace tw {

class ShowcasePage;

// 内置工具：全功能介绍与语音操作演示中心。
// 复用预生成的中文语音配音（.wav）与实机界面截图，零新增 Qt 运行库依赖，
// 支持章节切换、全程自动连播、同步字幕、一键跳转对应工具及浏览器打开独立演示页。
class ShowcaseTool : public ITool
{
public:
    ToolInfo info() const override;
    bool initialize(const ToolContext &context, QString *error) override;
    QVector<ToolPage> createPages() override;
    void activated() override;
    void deactivated() override;
    void shutdown() override;

private:
    ToolContext m_context;
    ShowcasePage *m_page = nullptr;
};

} // namespace tw
