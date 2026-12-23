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
  X,
  Lock,
  Sparkles,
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
const isDark = ref(localStorage.getItem('tw_theme') !== 'light')
const paletteOpen = ref(false)

// Live metrics state
const metrics = ref<SysInfoSnapshot | null>(null)
const cpuHistory = ref<number[]>([])
const memHistory = ref<number[]>([])
const diskHistory = ref<number[]>([])
const sseConnected = ref(false)

// Auth prompt state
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
    if (e.status === 401) authRequired.value = true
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

const splitMeta = computed(() => (splitTool.value ? TOOLS.find((t) => t.id === splitTool.value) : null))

function onKeyDown(e: KeyboardEvent) {
  const mod = e.ctrlKey || e.metaKey
  if (mod && e.key.toLowerCase() === 'k') {
    e.preventDefault()
    paletteOpen.value = !paletteOpen.value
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
  if (!authRequired.value) startMetrics()
})

onBeforeUnmount(() => {
  window.removeEventListener('keydown', onKeyDown)
  stopStream?.()
})
</script>

<template>
  <div class="ambient-canvas h-screen flex flex-col overflow-hidden text-[var(--text-primary)]">
    <!-- Floating Top Glass Navigation Bar (Web-Native Spatial Dock) -->
    <header class="px-4 pt-3 pb-2 shrink-0 z-20">
      <div class="max-w-[1520px] mx-auto glass-panel rounded-2xl px-3.5 py-2 flex items-center justify-between gap-3">
        <!-- Brand Anchor -->
        <button
          class="flex items-center gap-2.5 cursor-pointer group shrink-0"
          @click="activeTool = 'welcome'"
        >
          <div
            class="w-8 h-8 rounded-xl bg-gradient-to-br from-sky-400 via-indigo-500 to-violet-600 flex items-center justify-center text-white text-sm font-bold shadow-[0_0_20px_rgba(99,102,241,0.45)] group-hover:scale-105 transition-transform"
          >
            滕
          </div>
          <div class="text-left hidden xl:block">
            <div class="text-sm font-bold tracking-tight leading-none flex items-center gap-1.5">
              <span>滕王阁</span>
              <span class="text-[10px] font-mono px-1.5 py-0.5 rounded-md bg-sky-500/15 text-sky-400 font-medium">
                2.1.1
              </span>
            </div>
            <div class="text-[10px] text-[var(--text-muted)] mt-0.5 tracking-wide">KYLIN OPS STUDIO</div>
          </div>
        </button>

        <!-- Center Floating Pill Dock (All 8 Modules) -->
        <nav class="flex items-center gap-1 overflow-x-auto py-0.5 px-1 rounded-xl bg-[var(--bg-input)] border border-[var(--border-subtle)]">
          <button
            v-for="tool in TOOLS"
            :key="tool.id"
            class="relative px-3 py-1.5 rounded-lg text-xs font-medium inline-flex items-center gap-1.5 whitespace-nowrap cursor-pointer transition-all duration-200"
            :class="
              activeTool === tool.id
                ? 'bg-gradient-to-r from-sky-500/20 via-indigo-500/20 to-violet-500/20 text-[var(--text-primary)] shadow-[inset_0_0_0_1px_rgba(56,189,248,0.4)]'
                : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)] hover:bg-white/5'
            "
            @click="activeTool = tool.id"
          >
            <component
              :is="ICON_MAP[tool.id]"
              class="w-3.5 h-3.5 shrink-0 transition-transform"
              :style="{ color: activeTool === tool.id ? tool.accent : undefined }"
            />
            <span>{{ tool.title }}</span>
          </button>
        </nav>

        <!-- Right Quick Action Cluster -->
        <div class="flex items-center gap-2 shrink-0">
          <button
            class="btn-secondary !py-1.5 !px-2.5 text-xs text-[var(--text-secondary)]"
            title="速搜面板 (Ctrl+K)"
            @click="paletteOpen = true"
          >
            <Search class="w-3.5 h-3.5 text-sky-400" />
            <kbd class="hidden sm:inline text-[10px] font-mono opacity-75">Ctrl+K</kbd>
          </button>

          <button
            class="btn-secondary !py-1.5 !px-2.5 text-xs"
            :class="splitTool ? '!border-sky-400/50 !text-sky-400 !bg-sky-500/10' : ''"
            title="双栏分屏对照 (Ctrl+\)"
            @click="toggleSplit"
          >
            <Columns2 class="w-3.5 h-3.5" />
            <span class="hidden lg:inline">分屏</span>
          </button>

          <button
            class="btn-secondary !py-1.5 !px-2.5 text-xs"
            title="切换深/浅主题 (Ctrl+Shift+T)"
            @click="toggleTheme"
          >
            <Sun v-if="isDark" class="w-3.5 h-3.5 text-amber-400" />
            <Moon v-else class="w-3.5 h-3.5 text-indigo-400" />
          </button>
        </div>
      </div>
    </header>

    <!-- Main Full-Width Breathing Workspace -->
    <main class="flex-1 flex min-h-0 overflow-hidden px-4 pb-2 gap-4 max-w-[1552px] w-full mx-auto">
      <!-- Primary Pane -->
      <section class="flex-1 overflow-y-auto py-2 pr-1 min-w-0">
        <Transition name="view-fade" mode="out-in">
          <div :key="activeTool">
            <WelcomeView
              v-if="activeTool === 'welcome'"
              :metrics="metrics"
              :cpu-history="cpuHistory"
              :mem-history="memHistory"
              :disk-history="diskHistory"
              :sse-connected="sseConnected"
              @navigate="activeTool = $event"
              @open-in-split="openInSplit"
              @open-palette="paletteOpen = true"
            />
            <CompareView v-else-if="activeTool === 'compare'" />
            <DeployView v-else-if="activeTool === 'deploy'" />
            <ScriptsView v-else-if="activeTool === 'custom-scripts'" />
            <CoreAnalyzeView v-else-if="activeTool === 'core-analyze-high'" />
            <FilterUniqueView v-else-if="activeTool === 'filter-unique-high'" />
            <ParamCheckView v-else-if="activeTool === 'param-check-high'" />
            <SysInfoView v-else-if="activeTool === 'sysinfo'" :metrics="metrics" @refresh="fetchSysinfoOnce" />
          </div>
        </Transition>
      </section>

      <!-- Floating Split Pane -->
      <section
        v-if="splitTool"
        class="w-[46%] my-2 glass-card flex flex-col min-w-0 overflow-hidden"
      >
        <div class="h-11 px-3.5 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] flex items-center justify-between gap-2 shrink-0">
          <div class="flex items-center gap-2 min-w-0">
            <Sparkles class="w-3.5 h-3.5 text-sky-400 shrink-0" />
            <select v-model="splitTool" class="tw-select !py-1 !px-2 text-xs font-medium">
              <option v-for="t in TOOLS" :key="t.id" :value="t.id">{{ t.title }}</option>
            </select>
            <span class="text-[11px] text-[var(--text-muted)] truncate hidden xl:inline">
              {{ splitMeta?.subtitle }}
            </span>
          </div>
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
            @open-palette="paletteOpen = true"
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

    <!-- Ultra-Slim Live Telemetry Status Bar -->
    <footer class="px-4 pb-2.5 pt-0.5 shrink-0">
      <div class="max-w-[1520px] mx-auto flex items-center justify-between text-[11px] text-[var(--text-muted)] px-3 py-1.5 rounded-xl glass-panel font-mono">
        <div class="flex items-center gap-4">
          <span class="inline-flex items-center gap-1.5">
            <span
              class="w-1.5 h-1.5 rounded-full"
              :class="sseConnected ? 'bg-emerald-400 shadow-[0_0_8px_#10b981]' : 'bg-amber-400'"
            />
            <span class="text-[var(--text-secondary)]">
              {{ sseConnected ? 'C++17 共享引擎在线' : '连接中...' }}
            </span>
          </span>
          <span class="hidden sm:inline">{{ metrics?.hostName || 'localhost' }} · {{ metrics?.cpuArch || '-' }}</span>
        </div>

        <div class="flex items-center gap-4">
          <span class="inline-flex items-center gap-1.5">
            CPU <strong class="text-sky-400">{{ (metrics?.cpuPercent ?? 0).toFixed(0) }}%</strong>
          </span>
          <span class="inline-flex items-center gap-1.5">
            MEM <strong class="text-violet-400">{{ (metrics?.memPercent ?? 0).toFixed(0) }}%</strong>
          </span>
          <span class="hidden md:inline-flex items-center gap-1.5">
            DISK <strong class="text-emerald-400">{{ (metrics?.diskPercent ?? 0).toFixed(0) }}%</strong>
          </span>
        </div>
      </div>
    </footer>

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
        <div class="glass-card w-full max-w-md p-6 space-y-4 shadow-2xl">
          <div class="flex items-center gap-2.5 font-semibold text-base">
            <div class="w-8 h-8 rounded-xl bg-sky-500/15 flex items-center justify-center text-sky-400">
              <Lock class="w-4 h-4" />
            </div>
            <span>本地安全会话鉴权</span>
          </div>
          <p class="text-xs text-[var(--text-secondary)] leading-relaxed">
            请粘贴终端启动日志中打印的随机 Session Token，或直接打开终端输出的带 <code class="text-sky-400">?token=</code> 链接。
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
