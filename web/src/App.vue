<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import {
  LayoutGrid,
  FileDiff,
  Rocket,
  Terminal,
  Activity,
  Filter,
  FileCode2,
  Cpu,
  Search,
  Columns2,
  Sun,
  Moon,
  PanelLeftClose,
  PanelLeftOpen,
  X,
  Lock,
} from 'lucide-vue-next'
import {
  apiRequest,
  connectMetricsStream,
  initAuthFromUrl,
  setSessionToken,
  type SysInfoSnapshot,
} from './lib/api'
import { TOOLS, type ToolId } from './lib/tools'
import CommandPalette from './components/CommandPalette.vue'
import WelcomeView from './views/WelcomeView.vue'
import CompareView from './views/CompareView.vue'
import DeployView from './views/DeployView.vue'
import ScriptsView from './views/ScriptsView.vue'
import CoreAnalyzeView from './views/CoreAnalyzeView.vue'
import FilterUniqueView from './views/FilterUniqueView.vue'
import ParamCheckView from './views/ParamCheckView.vue'
import SysInfoView from './views/SysInfoView.vue'

const ICON_MAP: Record<ToolId, any> = {
  welcome: LayoutGrid,
  compare: FileDiff,
  deploy: Rocket,
  'custom-scripts': Terminal,
  'core-analyze-high': Activity,
  'filter-unique-high': Filter,
  'param-check-high': FileCode2,
  sysinfo: Cpu,
}

const activeTool = ref<ToolId>('welcome')
const splitTool = ref<ToolId | null>(null)
const sidebarCollapsed = ref(false)
const isDark = ref(localStorage.getItem('tw_theme') !== 'light')
const paletteOpen = ref(false)

// Live metrics state
const metrics = ref<SysInfoSnapshot | null>(null)
const cpuHistory = ref<number[]>([])
const memHistory = ref<number[]>([])
const diskHistory = ref<number[]>([])
const sseConnected = ref(false)

// Auth prompt state (if opened without ?token=...)
const authRequired = ref(false)
const tokenInput = ref('')
const authError = ref('')

let stopStream: (() => void) | null = null

function applyTheme() {
  document.documentElement.classList.toggle('dark', isDark.value)
  document.documentElement.classList.toggle('light', !isDark.value)
  localStorage.setItem('tw_theme', isDark.value ? 'dark' : 'light')
}

function toggleTheme() {
  isDark.value = !isDark.value
  applyTheme()
}

function pushMetrics(snap: SysInfoSnapshot) {
  metrics.value = snap
  cpuHistory.value = [...cpuHistory.value.slice(-35), snap.cpuPercent]
  memHistory.value = [...memHistory.value.slice(-35), snap.memPercent]
  diskHistory.value = [...diskHistory.value.slice(-35), snap.diskPercent]
}

async function fetchSysinfoOnce() {
  try {
    const snap = await apiRequest<SysInfoSnapshot>('/api/sysinfo')
    pushMetrics(snap)
    authRequired.value = false
  } catch (e: any) {
    if (e.status === 401) {
      authRequired.value = true
    }
  }
}

function startMetrics() {
  stopStream?.()
  stopStream = connectMetricsStream(pushMetrics, (ok) => {
    sseConnected.value = ok
  })
}

async function submitToken() {
  authError.value = ''
  try {
    setSessionToken(tokenInput.value)
    await apiRequest('/api/auth/session', { body: { token: tokenInput.value.trim() } })
    authRequired.value = false
    await fetchSysinfoOnce()
    startMetrics()
  } catch (e: any) {
    authError.value = e.message || 'Token 校验失败'
  }
}

function openInSplit(id: ToolId) {
  splitTool.value = id
}

function toggleSplit() {
  splitTool.value = splitTool.value ? null : activeTool.value === 'compare' ? 'sysinfo' : 'compare'
}

const activeMeta = computed(() => TOOLS.find((t) => t.id === activeTool.value)!)
const splitMeta = computed(() => (splitTool.value ? TOOLS.find((t) => t.id === splitTool.value) : null))

function onKeyDown(e: KeyboardEvent) {
  const mod = e.ctrlKey || e.metaKey
  if (mod && e.key.toLowerCase() === 'k') {
    e.preventDefault()
    paletteOpen.value = !paletteOpen.value
  } else if (mod && e.key.toLowerCase() === 'b') {
    e.preventDefault()
    sidebarCollapsed.value = !sidebarCollapsed.value
  } else if (mod && e.key === '\\') {
    e.preventDefault()
    toggleSplit()
  } else if (mod && e.shiftKey && e.key.toLowerCase() === 't') {
    e.preventDefault()
    toggleTheme()
  } else if (mod && e.key >= '1' && e.key <= '8') {
    const idx = Number(e.key) - 1
    if (TOOLS[idx]) {
      e.preventDefault()
      activeTool.value = TOOLS[idx].id
    }
  }
}

onMounted(async () => {
  applyTheme()
  initAuthFromUrl()
  window.addEventListener('keydown', onKeyDown)
  await fetchSysinfoOnce()
  if (!authRequired.value) {
    startMetrics()
  }
})

onBeforeUnmount(() => {
  window.removeEventListener('keydown', onKeyDown)
  stopStream?.()
})
</script>

<template>
  <div class="h-screen flex flex-col overflow-hidden bg-[var(--bg-canvas)] text-[var(--text-primary)]">
    <!-- Top 2px Aurora Energy Bar -->
    <div class="aurora-top-bar shrink-0" />

    <!-- Top Header -->
    <header class="h-12 px-3 border-b border-[var(--border-subtle)] bg-[var(--bg-surface)] flex items-center justify-between gap-3 shrink-0">
      <div class="flex items-center gap-2.5 min-w-0">
        <button
          class="btn-secondary !p-1.5"
          :title="sidebarCollapsed ? '展开侧栏 (Ctrl+B)' : '折叠侧栏 (Ctrl+B)'"
          @click="sidebarCollapsed = !sidebarCollapsed"
        >
          <PanelLeftOpen v-if="sidebarCollapsed" class="w-4 h-4" />
          <PanelLeftClose v-else class="w-4 h-4" />
        </button>

        <div class="flex items-center gap-2">
          <div class="w-6 h-6 rounded-lg bg-gradient-to-br from-sky-400 via-indigo-500 to-violet-600 flex items-center justify-center text-white text-xs font-bold shadow">
            滕
          </div>
          <span class="font-semibold text-sm tracking-tight hidden sm:inline">滕王阁</span>
          <span class="text-[11px] font-mono px-1.5 py-0.5 rounded bg-sky-500/15 text-sky-400">v2.1.1 Web</span>
        </div>

        <span class="text-[var(--border-subtle)] hidden md:inline">/</span>
        <span class="text-xs font-medium text-[var(--text-secondary)] truncate hidden md:inline">
          {{ activeMeta.title }}
        </span>
      </div>

      <div class="flex items-center gap-2">
        <button
          class="btn-secondary !py-1.5 text-xs text-[var(--text-secondary)] min-w-[150px] justify-between"
          @click="paletteOpen = true"
        >
          <span class="inline-flex items-center gap-1.5">
            <Search class="w-3.5 h-3.5 text-sky-400" /> 速搜模块
          </span>
          <kbd class="text-[10px] opacity-70 font-mono">Ctrl+K</kbd>
        </button>

        <button
          class="btn-secondary !py-1.5 text-xs"
          :class="splitTool ? '!border-sky-500/50 !text-sky-400' : ''"
          title="左右双栏分屏 (Ctrl+\)"
          @click="toggleSplit"
        >
          <Columns2 class="w-3.5 h-3.5" />
          <span class="hidden sm:inline">分屏</span>
        </button>

        <button
          class="btn-secondary !py-1.5 text-xs"
          title="切换主题 (Ctrl+Shift+T)"
          @click="toggleTheme"
        >
          <Sun v-if="isDark" class="w-3.5 h-3.5 text-amber-400" />
          <Moon v-else class="w-3.5 h-3.5 text-indigo-400" />
          <span class="hidden sm:inline">{{ isDark ? '浅色' : '暗色' }}</span>
        </button>
      </div>
    </header>

    <!-- Main Body -->
    <div class="flex-1 flex min-h-0 overflow-hidden">
      <!-- Collapsible Sidebar -->
      <aside
        class="border-r border-[var(--border-subtle)] bg-[var(--bg-surface)] flex flex-col py-2.5 px-2 transition-all duration-200 shrink-0"
        :class="sidebarCollapsed ? 'w-14' : 'w-48'"
      >
        <nav class="space-y-1 flex-1 overflow-y-auto">
          <button
            v-for="tool in TOOLS"
            :key="tool.id"
            class="w-full flex items-center gap-2.5 px-2.5 py-2 rounded-xl text-left transition-all cursor-pointer relative"
            :class="
              activeTool === tool.id
                ? 'bg-gradient-to-r from-sky-500/20 via-indigo-500/15 to-transparent text-[var(--text-primary)] font-semibold'
                : 'text-[var(--text-secondary)] hover:bg-[var(--bg-elevated)] hover:text-[var(--text-primary)]'
            "
            :title="sidebarCollapsed ? tool.title : undefined"
            @click="activeTool = tool.id"
          >
            <span
              v-if="activeTool === tool.id"
              class="absolute left-0 top-2 bottom-2 w-0.5 rounded-r bg-sky-400 shadow-[0_0_8px_#38bdf8]"
            />
            <component
              :is="ICON_MAP[tool.id]"
              class="w-4 h-4 shrink-0"
              :style="{ color: activeTool === tool.id ? tool.accent : undefined }"
            />
            <span v-if="!sidebarCollapsed" class="text-xs truncate">{{ tool.title }}</span>
          </button>
        </nav>

        <div
          v-if="!sidebarCollapsed"
          class="pt-2 mt-2 border-t border-[var(--border-subtle)] px-2 text-[11px] text-[var(--text-muted)] space-y-1 font-mono"
        >
          <div class="flex items-center justify-between">
            <span>CPU</span>
            <span class="text-sky-400">{{ (metrics?.cpuPercent ?? 0).toFixed(0) }}%</span>
          </div>
          <div class="flex items-center justify-between">
            <span>MEM</span>
            <span class="text-violet-400">{{ (metrics?.memPercent ?? 0).toFixed(0) }}%</span>
          </div>
        </div>
      </aside>

      <!-- Workspace Area (Single or Split View) -->
      <main class="flex-1 flex min-w-0 overflow-hidden">
        <!-- Primary Pane -->
        <section class="flex-1 overflow-y-auto p-5 min-w-0">
          <WelcomeView
            v-if="activeTool === 'welcome'"
            :metrics="metrics"
            :cpu-history="cpuHistory"
            :mem-history="memHistory"
            :disk-history="diskHistory"
            :sse-connected="sseConnected"
            @navigate="activeTool = $event"
            @open-in-split="openInSplit"
          />
          <CompareView v-else-if="activeTool === 'compare'" />
          <DeployView v-else-if="activeTool === 'deploy'" />
          <ScriptsView v-else-if="activeTool === 'custom-scripts'" />
          <CoreAnalyzeView v-else-if="activeTool === 'core-analyze-high'" />
          <FilterUniqueView v-else-if="activeTool === 'filter-unique-high'" />
          <ParamCheckView v-else-if="activeTool === 'param-check-high'" />
          <SysInfoView v-else-if="activeTool === 'sysinfo'" :metrics="metrics" @refresh="fetchSysinfoOnce" />
        </section>

        <!-- Optional Split Pane -->
        <section
          v-if="splitTool"
          class="w-1/2 border-l border-[var(--border-subtle)] flex flex-col min-w-0 bg-[var(--bg-canvas)]"
        >
          <div class="h-10 px-3 border-b border-[var(--border-subtle)] bg-[var(--bg-surface)] flex items-center justify-between gap-2 shrink-0">
            <select v-model="splitTool" class="tw-select !py-1 text-xs">
              <option v-for="t in TOOLS" :key="t.id" :value="t.id">{{ t.title }}</option>
            </select>
            <span class="text-[11px] text-[var(--text-muted)] truncate">{{ splitMeta?.subtitle }}</span>
            <button class="btn-secondary !p-1" title="关闭分屏" @click="splitTool = null">
              <X class="w-3.5 h-3.5" />
            </button>
          </div>
          <div class="flex-1 overflow-y-auto p-4">
            <WelcomeView
              v-if="splitTool === 'welcome'"
              :metrics="metrics"
              :cpu-history="cpuHistory"
              :mem-history="memHistory"
              :disk-history="diskHistory"
              :sse-connected="sseConnected"
              @navigate="splitTool = $event"
              @open-in-split="activeTool = $event"
            />
            <CompareView v-else-if="splitTool === 'compare'" />
            <DeployView v-else-if="splitTool === 'deploy'" />
            <ScriptsView v-else-if="splitTool === 'custom-scripts'" />
            <CoreAnalyzeView v-else-if="splitTool === 'core-analyze-high'" />
            <FilterUniqueView v-else-if="splitTool === 'filter-unique-high'" />
            <ParamCheckView v-else-if="splitTool === 'param-check-high'" />
            <SysInfoView v-else-if="splitTool === 'sysinfo'" :metrics="metrics" @refresh="fetchSysinfoOnce" />
          </div>
        </section>
      </main>
    </div>

    <!-- Command Palette -->
    <CommandPalette
      :open="paletteOpen"
      :is-dark="isDark"
      @close="paletteOpen = false"
      @select-tool="activeTool = $event"
      @open-in-split="openInSplit"
      @toggle-theme="toggleTheme"
    />

    <!-- Session Token Auth Modal -->
    <Teleport to="body">
      <div
        v-if="authRequired"
        class="fixed inset-0 z-50 flex items-center justify-center bg-black/75 backdrop-blur-md p-4"
      >
        <div class="glass-card w-full max-w-md p-5 space-y-4 shadow-2xl">
          <div class="flex items-center gap-2 font-semibold text-sm">
            <Lock class="w-4 h-4 text-sky-400" /> 本地安全会话鉴权
          </div>
          <p class="text-xs text-[var(--text-secondary)] leading-relaxed">
            为防止跨站或未授权进程调用本机运维接口，请粘贴终端启动日志中打印的随机 Session Token（或直接打开终端打印的带 <code class="text-sky-400">?token=</code> 链接）。
          </p>
          <input
            v-model="tokenInput"
            type="password"
            class="tw-input w-full text-xs font-mono"
            placeholder="输入 64 位十六进制 Token..."
            @keyup.enter="submitToken"
          />
          <div v-if="authError" class="text-xs text-rose-400">{{ authError }}</div>
          <button class="btn-primary w-full justify-center text-xs" @click="submitToken">
            验证并进入工作台
          </button>
        </div>
      </div>
    </Teleport>
  </div>
</template>
