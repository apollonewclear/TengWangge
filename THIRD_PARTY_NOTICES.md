# 第三方开源组件声明（Third-Party Notices）

滕王阁（TengWangge）`v2.0.0`（Git Tag `tengwangge_v2.0.0`）集成了以下开源软件组件，其原始许可证文件均完整保留于 `third_party/` 对应目录中：

| 组件名称 | 项目来源 | 许可证 | 仓库内路径 | 用途说明 |
| :--- | :--- | :---: | :--- | :--- |
| **MD4C** | https://github.com/mity/md4c | MIT | `third_party/md4c/` (`LICENSE.md`) | CommonMark + GFM 高速 C99 Markdown 解析与 HTML 渲染引擎（启用 `MD_FLAG_NOHTML` 安全转义） |
| **QSourceHighliter** | https://github.com/Waqar144/QSourceHighlite | MIT | `third_party/qsourcehighliter/` (`LICENSE`) | 零正则多语言高速语法高亮引擎（新增 `AiCyberDark` / `AiDaylight` 双套 AI 霓虹配色） |
| **QtWaitingSpinner** | https://github.com/snowwlex/QtWaitingSpinner | MIT | `third_party/qtwaitingspinner/` (`LICENSE`) | 平滑矢量微加载旋转动画组件，用于 AI 副驾推理状态指示 |

此外，本平台在运行时动态链接系统或自包含包内的 **Qt 5.15**（`Qt5Core`、`Qt5Gui`、`Qt5Widgets`、`Qt5Network` 及可选 `Qt5Svg`，LGPLv3）以及中文输入法桥接插件 **fcitx-qt5**（BSD/LGPL）。
