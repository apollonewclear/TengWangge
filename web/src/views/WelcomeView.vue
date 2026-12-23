<script setup lang="ts">
import { computed } from 'vue'
import {
  Rocket,
  FileDiff,
  Terminal,
  Activity,
  Filter,
  FileCode2,
  Cpu,
  Search,
  ArrowUpRight,
  Columns2,
  ChevronRight,
} from 'lucide-vue-next'
import type { SysInfoSnapshot } from '../lib/api'
import { formatBytes, formatUptime } from '../lib/api'
import type { ToolId } from '../lib/tools'

const props = defineProps<{
  metrics: SysInfoSnapshot | null
  cpuHistory: number[]
  memHistory: number[]
  diskHistory: number[]
  sseConnected: boolean
}>()

const emit = defineEmits<{
  (e: 'navigate', id: ToolId): void
  (e: 'openInSplit', id: ToolId): void
  (e: 'openPalette'): void
}>()

function buildSmoothSpark(values: number[]): { line: string; area: string; lastY: number } {
  const pts = values.length > 1 ? values : [values[0] ?? 12, values[0] ?? 12]
  const w = 180
  const h = 38
  const step = w / Math.max(1, pts.length - 1)
  const coords = pts.map((v, i) => ({
    x: i * step,
    y: h - (Math.min(100, Math.max(0, v)) / 100) * (h - 8) - 4,
  }))
  let line = `M ${coords[0].x.toFixed(1)} ${coords[0].y.toFixed(1)}`
  for (let i = 1; i < coords.length; i++) {
    const prev = coords[i - 1]
    const curr = coords[i]
    const cx = ((prev.x + curr.x) / 2).toFixed(1)
    line += ` C ${cx} ${prev.y.toFixed(1)}, ${cx} ${curr.y.toFixed(1)}, ${curr.x.toFixed(1)} ${curr.y.toFixed(1)}`
  }
  const area = `${line} L ${w} ${h} L 0 ${h} Z`
  return { line, area, lastY: coords[coords.length - 1]?.y ?? h - 4 }
}

const cpuSpark = computed(() => buildSmoothSpark(props.cpuHistory))
const memSpark = computed(() => buildSmoothSpark(props.memHistory))
const diskSpark = computed(() => buildSmoothSpark(props.diskHistory))
</script>

<template>
  <div class="space-y-5">
    <!-- Top Asymmetric Editorial Row: 7-col Cinematic Hero + 5-col Live Telemetry Tower -->
    <div class="grid grid-cols-1 lg:grid-cols-12 gap-4">
      <!-- Left 7-col Hero -->
      <section class="lg:col-span-7 aurora-hero p-6 flex flex-col justify-between gap-6">
        <div class="relative z-10 space-y-3">
          <div class="flex flex-wrap items-center gap-2">
            <span class="inline-flex items-center gap-1.5 text-[11px] font-mono px-2.5 py-1 rounded-full bg-sky-500/15 text-sky-400 border border-sky-400/30">
              ✦ KYLIN OPS STUDIO · v2.1.1
            </span>
            <span class="inline-flex items-center gap-1.5 text-[11px] font-mono px-2.5 py-1 rounded-full bg-white/5 text-[var(--text-secondary)] border border-[var(--border-subtle)]">
              {{ metrics?.hostName || 'kylin-host' }} · {{ metrics?.cpuArch || 'x86_64' }} · 运行 {{ formatUptime(metrics?.uptimeSeconds ?? 0) }}
            </span>
          </div>

          <h1 class="text-2xl sm:text-3xl font-bold tracking-tight leading-tight">
            更轻、更快的
            <span class="bg-gradient-to-r from-sky-400 via-indigo-400 to-violet-400 bg-clip-text text-transparent">
              现代运维工作台
            </span>
          </h1>

          <p class="text-xs sm:text-sm text-[var(--text-secondary)] max-w-xl leading-relaxed">
            与 Qt 原生桌面端共用同一套 C++17 核心引擎与 0700 隔离数据目录。零外网 CDN，打开浏览器即可完成多级部署、字符级 Diff、脚本进程组执行与 Core Dump 深度剖析。
          </p>
        </div>

        <!-- Inline Glass Command Search Trigger + Action Row -->
        <div class="relative z-10 space-y-3">
          <button
            class="w-full flex items-center justify-between gap-3 px-4 py-3 rounded-xl bg-[var(--bg-input)] border border-[var(--border-strong)] hover:border-sky-400/50 text-left transition-all cursor-pointer group"
            @click="emit('openPalette')"
          >
            <span class="inline-flex items-center gap-2.5 text-xs text-[var(--text-muted)] group-hover:text-[var(--text-secondary)]">
              <Search class="w-4 h-4 text-sky-400" />
              <span>搜索任意模块、切换主题或开启双栏分屏...</span>
            </span>
            <kbd class="text-[10px] font-mono px-2 py-0.5 rounded-md bg-[var(--bg-elevated)] text-[var(--text-secondary)] border border-[var(--border-subtle)]">
              Ctrl + K
            </kbd>
          </button>

          <div class="flex flex-wrap items-center gap-2">
            <button class="btn-primary text-xs" @click="emit('navigate', 'deploy')">
              <Rocket class="w-3.5 h-3.5" /> 进入平台部署
            </button>
            <button class="btn-secondary text-xs" @click="emit('navigate', 'compare')">
              <FileDiff class="w-3.5 h-3.5 text-indigo-400" /> 文件对比
            </button>
            <button class="btn-secondary text-xs" @click="emit('navigate', 'custom-scripts')">
              <Terminal class="w-3.5 h-3.5 text-emerald-400" /> 脚本工坊
            </button>
            <button class="btn-secondary text-xs" @click="emit('openInSplit', 'compare')">
              <Columns2 class="w-3.5 h-3.5 text-sky-400" /> 开启双栏分屏
            </button>
          </div>
        </div>
      </section>

      <!-- Right 5-col Live Telemetry Tower -->
      <section class="lg:col-span-5 grid grid-cols-1 gap-3">
        <!-- CPU -->
        <div
          class="glass-card glass-card-hover px-4 py-3.5 flex items-center justify-between gap-3 cursor-pointer"
          @click="emit('navigate', 'sysinfo')"
        >
          <div class="space-y-1">
            <div class="text-[11px] text-[var(--text-muted)] font-medium">CPU 实时算力</div>
            <div class="text-2xl font-bold font-mono text-sky-400 leading-none">
              {{ (metrics?.cpuPercent ?? 0).toFixed(1) }}<span class="text-sm font-normal opacity-70">%</span>
            </div>
            <div class="text-[11px] font-mono text-[var(--text-muted)]">Load {{ metrics?.loadAvg || '-' }}</div>
          </div>
          <svg viewBox="0 0 180 38" class="w-40 h-10 overflow-visible shrink-0">
            <defs>
              <linearGradient id="wCpu" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#38bdf8" stop-opacity="0.38" />
                <stop offset="100%" stop-color="#38bdf8" stop-opacity="0" />
              </linearGradient>
            </defs>
            <path :d="cpuSpark.area" fill="url(#wCpu)" />
            <path :d="cpuSpark.line" fill="none" stroke="#38bdf8" stroke-width="2" stroke-linecap="round" />
            <circle cx="180" :cy="cpuSpark.lastY" r="3.5" fill="#38bdf8" />
          </svg>
        </div>

        <!-- Memory -->
        <div
          class="glass-card glass-card-hover px-4 py-3.5 flex items-center justify-between gap-3 cursor-pointer"
          @click="emit('navigate', 'sysinfo')"
        >
          <div class="space-y-1">
            <div class="text-[11px] text-[var(--text-muted)] font-medium">物理内存占用</div>
            <div class="text-2xl font-bold font-mono text-violet-400 leading-none">
              {{ (metrics?.memPercent ?? 0).toFixed(1) }}<span class="text-sm font-normal opacity-70">%</span>
            </div>
            <div class="text-[11px] font-mono text-[var(--text-muted)]">
              {{ formatBytes(metrics?.memUsedBytes ?? 0) }} / {{ formatBytes(metrics?.memTotalBytes ?? 0) }}
            </div>
          </div>
          <svg viewBox="0 0 180 38" class="w-40 h-10 overflow-visible shrink-0">
            <defs>
              <linearGradient id="wMem" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#a855f7" stop-opacity="0.38" />
                <stop offset="100%" stop-color="#a855f7" stop-opacity="0" />
              </linearGradient>
            </defs>
            <path :d="memSpark.area" fill="url(#wMem)" />
            <path :d="memSpark.line" fill="none" stroke="#a855f7" stroke-width="2" stroke-linecap="round" />
            <circle cx="180" :cy="memSpark.lastY" r="3.5" fill="#a855f7" />
          </svg>
        </div>

        <!-- Disk -->
        <div
          class="glass-card glass-card-hover px-4 py-3.5 flex items-center justify-between gap-3 cursor-pointer"
          @click="emit('navigate', 'sysinfo')"
        >
          <div class="space-y-1">
            <div class="text-[11px] text-[var(--text-muted)] font-medium">根分区存储余量</div>
            <div class="text-2xl font-bold font-mono text-emerald-400 leading-none">
              {{ (metrics?.diskPercent ?? 0).toFixed(1) }}<span class="text-sm font-normal opacity-70">%</span>
            </div>
            <div class="text-[11px] font-mono text-[var(--text-muted)]">
              {{ formatBytes(metrics?.diskUsedBytes ?? 0) }} / {{ formatBytes(metrics?.diskTotalBytes ?? 0) }}
            </div>
          </div>
          <svg viewBox="0 0 180 38" class="w-40 h-10 overflow-visible shrink-0">
            <defs>
              <linearGradient id="wDisk" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#10b981" stop-opacity="0.38" />
                <stop offset="100%" stop-color="#10b981" stop-opacity="0" />
              </linearGradient>
            </defs>
            <path :d="diskSpark.area" fill="url(#wDisk)" />
            <path :d="diskSpark.line" fill="none" stroke="#10b981" stroke-width="2" stroke-linecap="round" />
            <circle cx="180" :cy="diskSpark.lastY" r="3.5" fill="#10b981" />
          </svg>
        </div>
      </section>
    </div>

    <!-- Asymmetric Featured Bento: 2 Flagship Visual Preview Cards -->
    <div class="grid grid-cols-1 lg:grid-cols-12 gap-4">
      <!-- Flagship 1: Deploy Pipeline Card -->
      <div
        class="lg:col-span-6 glass-card glass-card-hover p-5 cursor-pointer group flex flex-col justify-between gap-4"
        @click="emit('navigate', 'deploy')"
      >
        <div class="flex items-start justify-between">
          <div class="flex items-center gap-3">
            <div class="w-10 h-10 rounded-xl bg-violet-500/15 border border-violet-500/30 flex items-center justify-center text-violet-400">
              <Rocket class="w-5 h-5" />
            </div>
            <div>
              <div class="font-semibold text-sm flex items-center gap-2">
                <span>平台部署引擎</span>
                <span class="text-[10px] px-1.5 py-0.5 rounded bg-violet-500/15 text-violet-300">6 模块真引擎</span>
              </div>
              <div class="text-xs text-[var(--text-secondary)]">多级流程编排、配置改写、达梦/金仓 SQL 与事务级回退</div>
            </div>
          </div>
          <ArrowUpRight class="w-4 h-4 text-[var(--text-muted)] group-hover:text-violet-400 transition-colors" />
        </div>

        <!-- Mini Visual Pipeline Preview -->
        <div class="p-3 rounded-xl bg-[var(--bg-input)] border border-[var(--border-subtle)] flex items-center justify-between gap-1.5 text-[11px] font-mono overflow-x-auto">
          <span class="px-2.5 py-1 rounded-lg bg-sky-500/15 text-sky-400 border border-sky-500/30 shrink-0">1. 安全解压</span>
          <ChevronRight class="w-3.5 h-3.5 text-[var(--text-muted)] shrink-0" />
          <span class="px-2.5 py-1 rounded-lg bg-indigo-500/15 text-indigo-300 border border-indigo-500/30 shrink-0">2. 配置改写</span>
          <ChevronRight class="w-3.5 h-3.5 text-[var(--text-muted)] shrink-0" />
          <span class="px-2.5 py-1 rounded-lg bg-violet-500/15 text-violet-300 border border-violet-500/30 shrink-0">3. SQL 执行</span>
          <ChevronRight class="w-3.5 h-3.5 text-[var(--text-muted)] shrink-0" />
          <span class="px-2.5 py-1 rounded-lg bg-emerald-500/15 text-emerald-400 border border-emerald-500/30 shrink-0">4. 全量校验</span>
        </div>
      </div>

      <!-- Flagship 2: Compare Diff Card -->
      <div
        class="lg:col-span-6 glass-card glass-card-hover p-5 cursor-pointer group flex flex-col justify-between gap-4"
        @click="emit('navigate', 'compare')"
      >
        <div class="flex items-start justify-between">
          <div class="flex items-center gap-3">
            <div class="w-10 h-10 rounded-xl bg-indigo-500/15 border border-indigo-500/30 flex items-center justify-center text-indigo-400">
              <FileDiff class="w-5 h-5" />
            </div>
            <div>
              <div class="font-semibold text-sm flex items-center gap-2">
                <span>文件与目录智能对比</span>
                <span class="text-[10px] px-1.5 py-0.5 rounded bg-indigo-500/15 text-indigo-300">字符级 Diff</span>
              </div>
              <div class="text-xs text-[var(--text-secondary)]">文本并排、INI 语义比对、三方自动合并与目录树校验</div>
            </div>
          </div>
          <ArrowUpRight class="w-4 h-4 text-[var(--text-muted)] group-hover:text-indigo-400 transition-colors" />
        </div>

        <!-- Mini Visual Diff Preview -->
        <div class="p-2.5 rounded-xl bg-[var(--bg-input)] border border-[var(--border-subtle)] font-mono text-[11px] space-y-1">
          <div class="flex items-center gap-2 px-2 py-0.5 rounded bg-rose-500/12 text-rose-300">
            <span class="opacity-60">-</span> <span>port = 8080  # old config</span>
          </div>
          <div class="flex items-center gap-2 px-2 py-0.5 rounded bg-emerald-500/12 text-emerald-300">
            <span class="opacity-60">+</span> <span>port = 8088  # verified v2.1.1</span>
          </div>
        </div>
      </div>
    </div>

    <!-- Bottom Row: 5 Compact Bento Cards -->
    <div class="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-5 gap-3.5">
      <div
        v-for="item in [
          { id: 'custom-scripts', title: '自定义脚本', desc: '0600 持久化与进程组执行', icon: Terminal, color: '#10b981' },
          { id: 'param-check-high', title: '参数检查', desc: 'JSON/XML/INI AST 结构树', icon: FileCode2, color: '#06b6d4' },
          { id: 'core-analyze-high', title: '崩溃分析', desc: 'ELF + Core GDB 深度剖析', icon: Activity, color: '#f43f5e' },
          { id: 'filter-unique-high', title: '筛选去重', desc: '目录树扫描与安全清理', icon: Filter, color: '#f59e0b' },
          { id: 'sysinfo', title: '本机信息', desc: '270° 硬件仪表盘与网卡', icon: Cpu, color: '#22c55e' },
        ]"
        :key="item.id"
        class="glass-card glass-card-hover p-4 cursor-pointer group flex flex-col justify-between gap-3"
        @click="emit('navigate', item.id as ToolId)"
      >
        <div class="flex items-center justify-between">
          <div
            class="w-9 h-9 rounded-xl flex items-center justify-center border"
            :style="{ backgroundColor: `${item.color}18`, borderColor: `${item.color}40`, color: item.color }"
          >
            <component :is="item.icon" class="w-4 h-4" />
          </div>
          <button
            class="opacity-0 group-hover:opacity-100 btn-secondary !p-1"
            title="右侧分屏打开"
            @click.stop="emit('openInSplit', item.id as ToolId)"
          >
            <Columns2 class="w-3 h-3" />
          </button>
        </div>
        <div>
          <div class="font-semibold text-xs">{{ item.title }}</div>
          <div class="text-[11px] text-[var(--text-muted)] mt-0.5">{{ item.desc }}</div>
        </div>
      </div>
    </div>
  </div>
</template>
