<script setup lang="ts">
import { computed, onMounted, ref } from 'vue'
import { Plus, Save, Trash2, Play, Terminal, History } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'

interface ScriptItem {
  id: string
  name: string
  category: string
  runner: string
  description: string
  inlineCode: string
  timeoutSec: number
}

const scripts = ref<ScriptItem[]>([])
const history = ref<any[]>([])
const active = ref<ScriptItem>({
  id: '',
  name: '新建运维脚本',
  category: '自定义',
  runner: 'bash',
  description: '',
  inlineCode: '#!/usr/bin/env bash\nset -euo pipefail\necho "Hello TengWangge v2.1.1"\n',
  timeoutSec: 30,
})
const runResult = ref<any>(null)
const running = ref(false)
const saving = ref(false)
const errorMsg = ref('')

const lineCount = computed(() => Math.max(12, active.value.inlineCode.split('\n').length))

async function loadAll() {
  try {
    const [sRes, hRes] = await Promise.all([
      apiRequest<{ scripts: ScriptItem[] }>('/api/scripts'),
      apiRequest<{ history: any[] }>('/api/scripts/history'),
    ])
    scripts.value = sRes.scripts || []
    history.value = hRes.history || []
    if (scripts.value.length && !active.value.id) active.value = { ...scripts.value[0] }
  } catch (e: any) {
    errorMsg.value = e.message
  }
}

function selectScript(s: ScriptItem) {
  active.value = { ...s }
  runResult.value = null
}

function createNew() {
  active.value = {
    id: '',
    name: '新脚本',
    category: '自定义',
    runner: 'bash',
    description: '',
    inlineCode: '#!/usr/bin/env bash\nset -euo pipefail\n\n',
    timeoutSec: 30,
  }
}

async function saveScript() {
  saving.value = true
  errorMsg.value = ''
  try {
    const res = await apiRequest<{ script: ScriptItem }>('/api/scripts', { body: active.value })
    active.value = { ...res.script }
    await loadAll()
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    saving.value = false
  }
}

async function deleteScript(id: string) {
  if (!id) return
  try {
    await apiRequest(`/api/scripts/${encodeURIComponent(id)}`, { method: 'DELETE' })
    createNew()
    await loadAll()
  } catch (e: any) {
    errorMsg.value = e.message
  }
}

async function runScript() {
  running.value = true
  errorMsg.value = ''
  try {
    runResult.value = await apiRequest('/api/scripts/run', { body: active.value })
    const hRes = await apiRequest<{ history: any[] }>('/api/scripts/history')
    history.value = hRes.history || []
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    running.value = false
  }
}

onMounted(loadAll)
</script>

<template>
  <div class="grid grid-cols-1 lg:grid-cols-12 gap-4">
    <!-- Left Library -->
    <div class="lg:col-span-4 glass-card p-4 flex flex-col gap-3">
      <div class="flex items-center justify-between">
        <span class="text-xs font-semibold flex items-center gap-2">
          <Terminal class="w-4 h-4 text-emerald-400" /> 脚本工坊（与 Qt 端互通）
        </span>
        <button class="btn-secondary !py-1 text-xs" @click="createNew">
          <Plus class="w-3.5 h-3.5" /> 新建
        </button>
      </div>

      <div class="space-y-2 max-h-[380px] overflow-y-auto pr-1">
        <div
          v-for="s in scripts"
          :key="s.id"
          class="p-3 rounded-xl border cursor-pointer transition-all"
          :class="
            active.id === s.id
              ? 'bg-gradient-to-r from-emerald-500/15 to-sky-500/10 border-emerald-400/45'
              : 'bg-[var(--bg-input)] border-[var(--border-subtle)] hover:border-[var(--border-glow)]'
          "
          @click="selectScript(s)"
        >
          <div class="flex items-center justify-between gap-2">
            <span class="text-xs font-semibold truncate">{{ s.name }}</span>
            <span class="text-[10px] font-mono px-1.5 py-0.5 rounded bg-emerald-500/15 text-emerald-400">
              {{ s.runner }}
            </span>
          </div>
          <div class="text-[11px] text-[var(--text-muted)] truncate mt-1">{{ s.description || s.id }}</div>
        </div>
      </div>

      <!-- Recent History -->
      <div class="pt-3 border-t border-[var(--border-subtle)] space-y-2">
        <div class="text-xs font-medium text-[var(--text-secondary)] flex items-center gap-1.5">
          <History class="w-3.5 h-3.5" /> 最近执行历史
        </div>
        <div class="max-h-[160px] overflow-y-auto space-y-1.5">
          <div
            v-for="(h, i) in history.slice(0, 8)"
            :key="i"
            class="flex items-center justify-between text-[11px] px-2.5 py-1.5 rounded-lg bg-[var(--bg-input)] font-mono"
          >
            <span class="truncate max-w-[55%]">{{ h.name }}</span>
            <span :class="h.exitCode === 0 ? 'text-emerald-400' : 'text-rose-400'">
              exit {{ h.exitCode }} · {{ h.elapsedMs }}ms
            </span>
          </div>
          <div v-if="!history.length" class="text-[11px] text-[var(--text-muted)] py-2 text-center">暂无记录</div>
        </div>
      </div>
    </div>

    <!-- Right IDE Code Studio + Output Deck -->
    <div class="lg:col-span-8 space-y-4">
      <div v-if="errorMsg" class="p-3 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
        {{ errorMsg }}
      </div>

      <div class="code-window">
        <div class="code-window-bar flex-wrap gap-2">
          <div class="flex items-center gap-2">
            <span class="w-2.5 h-2.5 rounded-full bg-rose-500/75" />
            <span class="w-2.5 h-2.5 rounded-full bg-amber-500/75" />
            <span class="w-2.5 h-2.5 rounded-full bg-emerald-500/75" />
            <input
              v-model="active.name"
              class="ml-2 bg-transparent font-semibold text-xs outline-none border-b border-transparent focus:border-sky-400 px-1"
              placeholder="脚本名称"
            />
          </div>
          <div class="flex items-center gap-2">
            <select v-model="active.runner" class="tw-select !py-1 !px-2 text-[11px]">
              <option value="bash">Bash</option>
              <option value="sh">POSIX sh</option>
              <option value="python3">Python 3</option>
            </select>
            <input
              v-model.number="active.timeoutSec"
              type="number"
              min="1"
              max="300"
              class="tw-input !py-1 !px-2 text-[11px] w-16 font-mono"
              title="超时秒数"
            />
            <button class="btn-primary !py-1 !px-3 text-xs" :disabled="running" @click="runScript">
              <Play class="w-3.5 h-3.5" /> {{ running ? '执行中...' : '运行' }}
            </button>
            <button class="btn-secondary !py-1 !px-2.5 text-xs" :disabled="saving" @click="saveScript">
              <Save class="w-3.5 h-3.5" /> 保存
            </button>
            <button v-if="active.id" class="btn-danger !py-1 !px-2 text-xs" @click="deleteScript(active.id)">
              <Trash2 class="w-3.5 h-3.5" />
            </button>
          </div>
        </div>

        <!-- Line-numbered Code Surface -->
        <div class="flex bg-[var(--bg-input)] font-mono text-xs">
          <div class="py-3 px-3 text-right select-none text-[var(--text-muted)] border-r border-[var(--border-subtle)] leading-6">
            <div v-for="n in lineCount" :key="n">{{ n }}</div>
          </div>
          <textarea
            v-model="active.inlineCode"
            :rows="lineCount"
            spellcheck="false"
            class="flex-1 bg-transparent p-3 outline-none resize-none leading-6 text-[var(--text-primary)]"
            placeholder="# 输入 Shell / Python3 脚本代码..."
          />
        </div>
      </div>

      <!-- Terminal Output Deck -->
      <div v-if="runResult" class="code-window">
        <div class="code-window-bar text-xs font-mono">
          <span :class="runResult.ok ? 'text-emerald-400' : 'text-rose-400'">
            {{ runResult.timedOut ? '● 执行超时，已回收整棵进程组' : `● exit ${runResult.exitCode}` }}
          </span>
          <span class="text-[var(--text-muted)]">{{ runResult.elapsedMs }} ms</span>
        </div>
        <div class="p-3.5 space-y-2 font-mono text-xs bg-[var(--bg-input)]">
          <pre v-if="runResult.stdout" class="overflow-x-auto max-h-[240px] whitespace-pre-wrap">{{ runResult.stdout }}</pre>
          <pre v-if="runResult.stderr" class="text-rose-300 overflow-x-auto max-h-[180px] whitespace-pre-wrap">{{ runResult.stderr }}</pre>
        </div>
      </div>
    </div>
  </div>
</template>
