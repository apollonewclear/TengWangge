<script setup lang="ts">
import { computed } from 'vue'
import {
  Rocket,
  FileDiff,
  Terminal,
  Activity,
  Cpu,
  HardDrive,
  MemoryStick,
  ArrowUpRight,
  Columns2,
} from 'lucide-vue-next'
import type { SysInfoSnapshot } from '../lib/api'
import { formatBytes } from '../lib/api'
import { TOOLS, type ToolId } from '../lib/tools'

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
}>()

function buildSparkPath(values: number[]): { line: string; area: string; lastY: number } {
  const pts = values.length > 1 ? values : [values[0] ?? 0, values[0] ?? 0]
  const w = 220
  const h = 44
  const step = w / Math.max(1, pts.length - 1)
  const coords = pts.map((v, i) => {
    const x = i * step
    const y = h - (Math.min(100, Math.max(0, v)) / 100) * (h - 8) - 4
    return { x, y }
  })
  const line = coords.map((p, i) => `${i === 0 ? 'M' : 'L'} ${p.x.toFixed(1)} ${p.y.toFixed(1)}`).join(' ')
  const area = `${line} L ${w} ${h} L 0 ${h} Z`
  return { line, area, lastY: coords[coords.length - 1]?.y ?? h - 4 }
}

const cpuSpark = computed(() => buildSparkPath(props.cpuHistory))
const memSpark = computed(() => buildSparkPath(props.memHistory))
const diskSpark = computed(() => buildSparkPath(props.diskHistory))

const bentoTools = computed(() => TOOLS.filter((t) => t.id !== 'welcome'))
</script>

<template>
  <div class="space-y-5">
    <!-- Aurora Hero Banner -->
    <section class="aurora-hero p-5">
      <div class="relative z-10 flex flex-col lg:flex-row lg:items-center lg:justify-between gap-4">
        <div class="space-y-2">
          <div class="flex items-center gap-2.5 flex-wrap">
            <span class="text-xs font-semibold tracking-wider uppercase text-sky-400">
              ✦ TENGWANGGE · KYLIN OPS WORKBENCH v2.1.1
            </span>
            <span
              class="inline-flex items-center gap-1.5 text-[11px] px-2 py-0.5 rounded-full border"
              :class="
                sseConnected
                  ? 'bg-emerald-500/10 text-emerald-400 border-emerald-500/30'
                  : 'bg-amber-500/10 text-amber-400 border-amber-500/30'
              "
            >
              <span
                class="w-1.5 h-1.5 rounded-full"
                :class="sseConnected ? 'bg-emerald-400 animate-pulse' : 'bg-amber-400'"
              />
              {{ sseConnected ? 'C++17 真引擎已连接' : '连接本地引擎中...' }}
            </span>
          </div>
          <h1 class="text-xl font-bold tracking-tight">滕王阁 · 麒麟运维工作台态势中枢</h1>
          <p class="text-xs text-[var(--text-secondary)] max-w-2xl">
            Vue 3 现代离线 Web UI + 零重写复用 C++17 核心引擎（{{ metrics?.osName || 'Linux' }} ·
            {{ metrics?.cpuArch || 'x86_64' }} · 8 大生产模块 · 零外网 CDN）
          </p>
        </div>

        <div class="flex flex-wrap items-center gap-2">
          <button class="btn-primary text-xs" @click="emit('navigate', 'deploy')">
            <Rocket class="w-3.5 h-3.5" /> 平台部署
          </button>
          <button class="btn-secondary text-xs" @click="emit('navigate', 'compare')">
            <FileDiff class="w-3.5 h-3.5 text-indigo-400" /> 文件对比
          </button>
          <button class="btn-secondary text-xs" @click="emit('navigate', 'custom-scripts')">
            <Terminal class="w-3.5 h-3.5 text-emerald-400" /> 自定义脚本
          </button>
          <button class="btn-secondary text-xs" @click="emit('navigate', 'core-analyze-high')">
            <Activity class="w-3.5 h-3.5 text-rose-400" /> 崩溃分析
          </button>
        </div>
      </div>
    </section>

    <!-- 3 Live Telemetry Sparkline Cards -->
    <section class="grid grid-cols-1 md:grid-cols-3 gap-4">
      <div class="glass-card p-4 relative overflow-hidden">
        <div class="flex items-center justify-between mb-2">
          <div class="flex items-center gap-2 text-xs text-[var(--text-secondary)]">
            <Cpu class="w-4 h-4 text-sky-400" />
            <span>CPU 实时算力态势</span>
          </div>
          <span class="text-xs font-mono text-[var(--text-muted)]">{{ metrics?.cpuArch || '-' }}</span>
        </div>
        <div class="flex items-end justify-between gap-3">
          <div>
            <div class="text-2xl font-bold font-mono text-sky-400">
              {{ (metrics?.cpuPercent ?? 0).toFixed(1) }}%
            </div>
            <div class="text-[11px] text-[var(--text-muted)] mt-1 font-mono">
              Load: {{ metrics?.loadAvg || '-' }}
            </div>
          </div>
          <svg viewBox="0 0 220 44" class="w-44 h-11 overflow-visible">
            <defs>
              <linearGradient id="cpuGrad" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#38bdf8" stop-opacity="0.35" />
                <stop offset="100%" stop-color="#38bdf8" stop-opacity="0" />
              </linearGradient>
            </defs>
            <path :d="cpuSpark.area" fill="url(#cpuGrad)" />
            <path :d="cpuSpark.line" fill="none" stroke="#38bdf8" stroke-width="2" stroke-linecap="round" />
            <circle cx="220" :cy="cpuSpark.lastY" r="3.5" fill="#38bdf8" />
          </svg>
        </div>
      </div>

      <div class="glass-card p-4 relative overflow-hidden">
        <div class="flex items-center justify-between mb-2">
          <div class="flex items-center gap-2 text-xs text-[var(--text-secondary)]">
            <MemoryStick class="w-4 h-4 text-violet-400" />
            <span>物理内存矩阵</span>
          </div>
          <span class="text-xs font-mono text-[var(--text-muted)]">
            {{ formatBytes(metrics?.memUsedBytes ?? 0) }} / {{ formatBytes(metrics?.memTotalBytes ?? 0) }}
          </span>
        </div>
        <div class="flex items-end justify-between gap-3">
          <div>
            <div class="text-2xl font-bold font-mono text-violet-400">
              {{ (metrics?.memPercent ?? 0).toFixed(1) }}%
            </div>
            <div class="text-[11px] text-[var(--text-muted)] mt-1">实时 /proc/meminfo 采样</div>
          </div>
          <svg viewBox="0 0 220 44" class="w-44 h-11 overflow-visible">
            <defs>
              <linearGradient id="memGrad" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#a855f7" stop-opacity="0.35" />
                <stop offset="100%" stop-color="#a855f7" stop-opacity="0" />
              </linearGradient>
            </defs>
            <path :d="memSpark.area" fill="url(#memGrad)" />
            <path :d="memSpark.line" fill="none" stroke="#a855f7" stroke-width="2" stroke-linecap="round" />
            <circle cx="220" :cy="memSpark.lastY" r="3.5" fill="#a855f7" />
          </svg>
        </div>
      </div>

      <div class="glass-card p-4 relative overflow-hidden">
        <div class="flex items-center justify-between mb-2">
          <div class="flex items-center gap-2 text-xs text-[var(--text-secondary)]">
            <HardDrive class="w-4 h-4 text-emerald-400" />
            <span>根分区存储余量</span>
          </div>
          <span class="text-xs font-mono text-[var(--text-muted)]">
            {{ formatBytes(metrics?.diskUsedBytes ?? 0) }} / {{ formatBytes(metrics?.diskTotalBytes ?? 0) }}
          </span>
        </div>
        <div class="flex items-end justify-between gap-3">
          <div>
            <div class="text-2xl font-bold font-mono text-emerald-400">
              {{ (metrics?.diskPercent ?? 0).toFixed(1) }}%
            </div>
            <div class="text-[11px] text-[var(--text-muted)] mt-1">根目录 / 实时吞吐余量</div>
          </div>
          <svg viewBox="0 0 220 44" class="w-44 h-11 overflow-visible">
            <defs>
              <linearGradient id="diskGrad" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stop-color="#10b981" stop-opacity="0.35" />
                <stop offset="100%" stop-color="#10b981" stop-opacity="0" />
              </linearGradient>
            </defs>
            <path :d="diskSpark.area" fill="url(#diskGrad)" />
            <path :d="diskSpark.line" fill="none" stroke="#10b981" stroke-width="2" stroke-linecap="round" />
            <circle cx="220" :cy="diskSpark.lastY" r="3.5" fill="#10b981" />
          </svg>
        </div>
      </div>
    </section>

    <!-- 7-Module Bento Matrix -->
    <section>
      <div class="flex items-center justify-between mb-3">
        <h2 class="text-sm font-semibold">核心运维工作台模块矩阵</h2>
        <span class="text-xs text-[var(--text-muted)]">单击直达 · 右上角按钮支持左右双栏分屏对照</span>
      </div>
      <div class="grid grid-cols-1 md:grid-cols-2 xl:grid-cols-3 gap-3.5">
        <div
          v-for="tool in bentoTools"
          :key="tool.id"
          class="glass-card glass-card-hover p-4 cursor-pointer group flex flex-col justify-between gap-3"
          @click="emit('navigate', tool.id)"
        >
          <div class="flex items-start justify-between gap-2">
            <div class="flex items-center gap-2.5">
              <div
                class="w-9 h-9 rounded-xl flex items-center justify-center border"
                :style="{
                  backgroundColor: `${tool.accent}18`,
                  borderColor: `${tool.accent}44`,
                  color: tool.accent,
                }"
              >
                <span class="w-2.5 h-2.5 rounded-full" :style="{ backgroundColor: tool.accent }" />
              </div>
              <div>
                <div class="flex items-center gap-2">
                  <span class="font-semibold text-sm">{{ tool.title }}</span>
                  <span
                    class="text-[10px] px-1.5 py-0.5 rounded-md font-medium"
                    :style="{ backgroundColor: `${tool.accent}20`, color: tool.accent }"
                  >
                    {{ tool.badge }}
                  </span>
                </div>
                <div class="text-[11px] text-[var(--text-muted)]">{{ tool.category }}</div>
              </div>
            </div>

            <div class="flex items-center gap-1">
              <button
                class="opacity-0 group-hover:opacity-100 btn-secondary !p-1.5 text-[11px]"
                title="在右侧分屏打开"
                @click.stop="emit('openInSplit', tool.id)"
              >
                <Columns2 class="w-3.5 h-3.5" />
              </button>
              <ArrowUpRight class="w-4 h-4 text-[var(--text-muted)] group-hover:text-sky-400 transition-colors" />
            </div>
          </div>

          <p class="text-xs text-[var(--text-secondary)] leading-relaxed">{{ tool.subtitle }}</p>
        </div>
      </div>
    </section>
  </div>
</template>
