<script setup lang="ts">
import { computed } from 'vue'
import { Server, Network, RefreshCw } from 'lucide-vue-next'
import type { SysInfoSnapshot } from '../lib/api'
import { formatBytes, formatUptime } from '../lib/api'

const props = defineProps<{
  metrics: SysInfoSnapshot | null
}>()

const emit = defineEmits<{
  (e: 'refresh'): void
}>()

const RADIUS = 52
const CIRCUMFERENCE = 2 * Math.PI * RADIUS
const ARC_LEN = CIRCUMFERENCE * 0.75 // 270 deg

function gaugeOffset(pct: number): number {
  const clamped = Math.min(100, Math.max(0, pct || 0))
  return ARC_LEN * (1 - clamped / 100)
}

const gauges = computed(() => [
  {
    label: 'CPU 占用',
    pct: props.metrics?.cpuPercent ?? 0,
    sub: `负载 ${props.metrics?.loadAvg || '-'}`,
    color: '#38bdf8',
  },
  {
    label: '物理内存',
    pct: props.metrics?.memPercent ?? 0,
    sub: `${formatBytes(props.metrics?.memUsedBytes ?? 0)} / ${formatBytes(props.metrics?.memTotalBytes ?? 0)}`,
    color: '#a855f7',
  },
  {
    label: '根分区存储',
    pct: props.metrics?.diskPercent ?? 0,
    sub: `${formatBytes(props.metrics?.diskUsedBytes ?? 0)} / ${formatBytes(props.metrics?.diskTotalBytes ?? 0)}`,
    color: '#10b981',
  },
])
</script>

<template>
  <div class="space-y-5">
    <div class="flex items-center justify-between">
      <div>
        <h2 class="text-base font-semibold">本机硬件与系统实时巡检</h2>
        <p class="text-xs text-[var(--text-secondary)]">由 C++17 后端实时采集 /proc 与 /sys/class/net 并经 SSE 推送</p>
      </div>
      <button class="btn-secondary text-xs" @click="emit('refresh')">
        <RefreshCw class="w-3.5 h-3.5" /> 立即刷新
      </button>
    </div>

    <!-- 3 x 270° Radial Gauges -->
    <div class="grid grid-cols-1 md:grid-cols-3 gap-4">
      <div v-for="g in gauges" :key="g.label" class="glass-card p-5 flex flex-col items-center">
        <div class="relative w-36 h-36 flex items-center justify-center">
          <svg viewBox="0 0 130 130" class="w-full h-full -rotate-[225deg]">
            <circle
              cx="65"
              cy="65"
              :r="RADIUS"
              fill="none"
              stroke="rgba(148,163,184,0.16)"
              stroke-width="10"
              stroke-linecap="round"
              :stroke-dasharray="`${ARC_LEN} ${CIRCUMFERENCE}`"
            />
            <circle
              cx="65"
              cy="65"
              :r="RADIUS"
              fill="none"
              :stroke="g.color"
              stroke-width="10"
              stroke-linecap="round"
              :stroke-dasharray="`${ARC_LEN} ${CIRCUMFERENCE}`"
              :stroke-dashoffset="gaugeOffset(g.pct)"
              class="transition-all duration-500"
            />
          </svg>
          <div class="absolute inset-0 flex flex-col items-center justify-center">
            <span class="text-2xl font-bold font-mono" :style="{ color: g.color }">
              {{ g.pct.toFixed(1) }}%
            </span>
            <span class="text-xs text-[var(--text-secondary)] mt-0.5">{{ g.label }}</span>
          </div>
        </div>
        <div class="text-[11px] font-mono text-[var(--text-muted)] text-center">{{ g.sub }}</div>
      </div>
    </div>

    <!-- Host & Kernel Info -->
    <div class="grid grid-cols-1 lg:grid-cols-2 gap-4">
      <div class="glass-card p-4 space-y-3">
        <div class="flex items-center gap-2 font-semibold text-sm">
          <Server class="w-4 h-4 text-sky-400" /> 主机与内核规格
        </div>
        <div class="grid grid-cols-2 gap-y-2.5 gap-x-4 text-xs">
          <div class="text-[var(--text-muted)]">主机名</div>
          <div class="font-mono">{{ metrics?.hostName || '-' }}</div>
          <div class="text-[var(--text-muted)]">操作系统</div>
          <div>{{ metrics?.osName || '-' }}</div>
          <div class="text-[var(--text-muted)]">内核版本</div>
          <div class="font-mono break-all">{{ metrics?.kernelType }} {{ metrics?.kernelVersion }}</div>
          <div class="text-[var(--text-muted)]">CPU 架构</div>
          <div class="font-mono">{{ metrics?.cpuArch || '-' }}</div>
          <div class="text-[var(--text-muted)]">运行时长</div>
          <div class="font-mono">{{ formatUptime(metrics?.uptimeSeconds ?? 0) }}</div>
          <div class="text-[var(--text-muted)]">当前用户</div>
          <div class="font-mono">{{ metrics?.user || '-' }}</div>
          <div class="text-[var(--text-muted)]">隔离数据目录</div>
          <div class="font-mono break-all text-[11px]">{{ metrics?.dataDir || '-' }}</div>
        </div>
      </div>

      <div class="glass-card p-4 space-y-3">
        <div class="flex items-center gap-2 font-semibold text-sm">
          <Network class="w-4 h-4 text-emerald-400" /> 网络接口状态
        </div>
        <div class="overflow-x-auto">
          <table class="w-full text-xs text-left">
            <thead>
              <tr class="text-[var(--text-muted)] border-b border-[var(--border-subtle)]">
                <th class="py-2 font-medium">接口</th>
                <th class="py-2 font-medium">状态</th>
                <th class="py-2 font-medium">MAC 地址</th>
              </tr>
            </thead>
            <tbody class="divide-y divide-[var(--border-subtle)] font-mono">
              <tr v-for="nic in metrics?.nics || []" :key="nic.name">
                <td class="py-2 font-medium">{{ nic.name }}</td>
                <td class="py-2">
                  <span
                    class="px-2 py-0.5 rounded-full text-[11px]"
                    :class="
                      nic.state === 'up'
                        ? 'bg-emerald-500/15 text-emerald-400'
                        : 'bg-slate-500/15 text-[var(--text-muted)]'
                    "
                  >
                    {{ nic.state || 'unknown' }}
                  </span>
                </td>
                <td class="py-2 text-[var(--text-secondary)]">{{ nic.mac || '-' }}</td>
              </tr>
              <tr v-if="!metrics?.nics?.length">
                <td colspan="3" class="py-6 text-center text-[var(--text-muted)]">未检测到网卡信息</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>
  </div>
</template>
