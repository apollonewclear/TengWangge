#include "tools/builtin_tools.h"

#include "tools/compare/compare_tool.h"
#include "tools/core_analyze_high/high_tool.h"
#include "tools/custom_scripts/custom_scripts_tool.h"
#include "tools/deploy/deploy_tool.h"
#include "tools/filter_unique_high/high_filter_tool.h"
#include "tools/param_check_high/check_high_tool.h"
#include "tools/showcase/showcase_tool.h"
#include "tools/sysinfo/sysinfo_tool.h"
#include "tools/task_demo/task_demo_tool.h"
#include "tools/welcome/welcome_tool.h"

#include <memory>

namespace tw {

bool registerBuiltinTools(ToolRegistry &registry, QString *error)
{
    return registry.add(std::make_unique<WelcomeTool>(), error)
        && registry.add(std::make_unique<ShowcaseTool>(), error)
        && registry.add(std::make_unique<CompareTool>(), error)
        && registry.add(std::make_unique<DeployTool>(), error)
        && registry.add(std::make_unique<CustomScriptsTool>(), error)
        && registry.add(std::make_unique<HighAnalyzeTool>(), error)
        && registry.add(std::make_unique<HighFilterTool>(), error)
        && registry.add(std::make_unique<ParamCheckHighTool>(), error)
        && registry.add(std::make_unique<TaskDemoTool>(), error)
        && registry.add(std::make_unique<SysInfoTool>(), error);
}

} // namespace tw
