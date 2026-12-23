export type ToolId =
  | 'welcome'
  | 'compare'
  | 'deploy'
  | 'custom-scripts'
  | 'core-analyze-high'
  | 'filter-unique-high'
  | 'param-check-high'
  | 'sysinfo'

export interface ToolMeta {
  id: ToolId
  title: string
  subtitle: string
  category: string
  badge: string
  accent: string
  shortcut: string
}

export const TOOLS: ToolMeta[] = [
  {
    id: 'welcome',
    title: '概览',
    subtitle: '实时算力波形、核心入口与 8 大模块态势总览',
    category: '态势中枢',
    badge: '实时遥测',
    accent: '#38bdf8',
    shortcut: 'Ctrl+1',
  },
  {
    id: 'compare',
    title: '文件对比',
    subtitle: '文本字符级 Diff、INI 语义比对、三方合并与目录树对比',
    category: '文件与配置',
    badge: '分屏搭档',
    accent: '#818cf8',
    shortcut: 'Ctrl+2',
  },
  {
    id: 'deploy',
    title: '平台部署',
    subtitle: '多级编排、全格式配置改写、预检、实机执行与全量校验',
    category: '核心运维',
    badge: '真引擎',
    accent: '#a855f7',
    shortcut: 'Ctrl+3',
  },
  {
    id: 'custom-scripts',
    title: '自定义脚本',
    subtitle: '0600 持久化脚本库、进程组隔离异步执行与运行历史',
    category: '脚本工坊',
    badge: '可执行',
    accent: '#10b981',
    shortcut: 'Ctrl+4',
  },
  {
    id: 'core-analyze-high',
    title: '崩溃分析',
    subtitle: 'Linux ELF + Core 转储信号识别、GDB 堆栈剖析与处置建议',
    category: '故障诊断',
    badge: 'GDB 剖析',
    accent: '#f43f5e',
    shortcut: 'Ctrl+5',
  },
  {
    id: 'filter-unique-high',
    title: '筛选去重',
    subtitle: '目录树关键字极速扫描、越界软链拦截与二次确认安全清理',
    category: '数据治理',
    badge: '安全清理',
    accent: '#f59e0b',
    shortcut: 'Ctrl+6',
  },
  {
    id: 'param-check-high',
    title: '参数检查',
    subtitle: 'JSON / XML / INI 实时语法校验、行列报错与可视化结构树',
    category: '配置核验',
    badge: '结构树',
    accent: '#06b6d4',
    shortcut: 'Ctrl+7',
  },
  {
    id: 'sysinfo',
    title: '本机信息',
    subtitle: '270° 环形硬件仪表盘与内核、存储、网卡实时巡检',
    category: '态势中枢',
    badge: 'SSE 推送',
    accent: '#22c55e',
    shortcut: 'Ctrl+8',
  },
]
