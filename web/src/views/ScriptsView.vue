<script setup lang="ts">
import { onMounted, ref } from 'vue'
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

async function loadAll() {
  try {
    const [sRes, hRes] = await Promise.all([
      apiRequest<{ scripts: ScriptItem[] }>('/api/scripts'),
      apiRequest<{ history: any[] }>('/api/scripts/history'),
    ])
    scripts.value = sRes.scripts || []
    history.value = hRes.history || []
    if (scripts.value.length && !active.value.id) {
      active.value = { ...scripts.value[0] }
    }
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
    <!-- Left List -->
    <div class="lg:col-span-4 glass-card p-3 flex flex-col gap-3">
      <div class="flex items-center justify-between">
        <span class="text-xs font-semibold flex items-center gap-1.5">
          <Terminal class="w-4 h-4 text-emerald-400" /> 脚本库（0600 隔离存储）
        </span>
        <button class="btn-secondary !py-1 text-xs" @click="createNew">
          <Plus class="w-3.5 h-3.5" /> 新建
        </button>
      </div>

      <div class="space-y-1.5 max-h-[420px] overflow-y-auto">
        <div
          v-for="s in scripts"
          :key="s.id"
          class="p-2.5 rounded-xl border cursor-pointer transition-colors"
          :class="
            active.id === s.id
              ? 'bg-sky-500/12 border-sky-500/40'
              : 'bg-[var(--bg-elevated)] border-[var(--border-subtle)] hover:border-[var(--border-glow)]'
          "
          @click="selectScript(s)"
        >
          <div class="flex items-center justify-between gap-2">
            <span class="text-xs font-semibold truncate">{{ s.name }}</span>
            <span class="text-[10px] font-mono px-1.5 py-0.5 rounded bg-emerald-500/15 text-emerald-400">
              {{ s.runner }}
            </span>
          </div>
          <div class="text-[11px] text-[var(--text-muted)] truncate mt-0.5">{{ s.description || s.id }}</div>
        </div>
      </div>

      <!-- Recent History -->
      <div class="pt-2 border-t border-[var(--border-subtle)] space-y-1.5">
        <div class="text-xs font-medium text-[var(--text-secondary)] flex items-center gap-1.5">
          <History class="w-3.5 h-3.5" /> 最近执行记录
        </div>
        <div class="max-h-[160px] overflow-y-auto space-y-1">
          <div
            v-for="(h, i) in history.slice(0, 8)"
            :key="i"
            class="flex items-center justify-between text-[11px] px-2 py-1 rounded bg-[var(--bg-canvas)] font-mono"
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

    <!-- Right Editor & Output -->
    <div class="lg:col-span-8 space-y-3">
      <div v-if="errorMsg" class="p-3 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
        {{ errorMsg }}
      </div>

      <div class="glass-card p-4 space-y-3">
        <div class="grid grid-cols-1 md:grid-cols-3 gap-2.5">
          <input v-model="active.name" class="tw-input text-xs" placeholder="脚本名称" />
          <select v-model="active.runner" class="tw-select text-xs">
            <option value="bash">Bash (/bin/bash)</option>
            <option value="sh">POSIX sh (/bin/sh)</option>
            <option value="python3">Python 3 (python3)</option>
          </select>
          <input v-model.number="active.timeoutSec" type="number" min="1" max="300" class="tw-input text-xs" placeholder="超时(秒)" />
        </div>
        <input v-model="active.description" class="tw-input w-full text-xs" placeholder="功能说明（可选）" />

        <textarea
          v-model="active.inlineCode"
          rows="11"
          spellcheck="false"
          class="tw-textarea w-full font-mono text-xs leading-relaxed"
          placeholder="# 输入 Shell / Python3 脚本代码..."
        />

        <div class="flex flex-wrap items-center justify-between gap-2">
          <div class="flex items-center gap-2">
            <button class="btn-primary text-xs" :disabled="running" @click="runScript">
              <Play class="w-3.5 h-3.5" /> {{ running ? '执行中...' : '立即执行（进程组隔离）' }}
            </button>
            <button class="btn-secondary text-xs" :disabled="saving" @click="saveScript">
              <Save class="w-3.5 h-3.5" /> 保存脚本
            </button>
          </div>
          <button v-if="active.id" class="btn-danger text-xs" @click="deleteScript(active.id)">
            <Trash2 class="w-3.5 h-3.5" /> 删除
          </button>
        </div>
      </div>

      <!-- Execution Output -->
      <div v-if="runResult" class="glass-card p-4 space-y-2">
        <div class="flex items-center justify-between text-xs font-mono">
          <span :class="runResult.ok ? 'text-emerald-400' : 'text-rose-400'">
            {{ runResult.timedOut ? '执行超时已强制回收进程组' : `退出码: ${runResult.exitCode}` }}
          </span>
          <span class="text-[var(--text-muted)]">耗时 {{ runResult.elapsedMs }} ms</span>
        </div>
        <pre
          v-if="runResult.stdout"
          class="p-3 rounded-lg bg-[var(--bg-canvas)] border border-[var(--border-subtle)] font-mono text-xs overflow-x-auto max-h-[240px]"
        >{{ runResult.stdout }}</pre>
        <pre
          v-if="runResult.stderr"
          class="p-3 rounded-lg bg-rose-500/10 border border-rose-500/30 text-rose-300 font-mono text-xs overflow-x-auto max-h-[180px]"
        >{{ runResult.stderr }}</pre>
      </div>
    </div>
  </div>
</template>
