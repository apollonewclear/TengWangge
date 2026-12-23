<script setup lang="ts">
import { ref } from 'vue'
import { Activity, FolderOpen, Play } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'
import FilePickerModal from '../components/FilePickerModal.vue'

const corePath = ref('')
const programPath = ref('')
const debugPath = ref('')
const result = ref<any>(null)
const loading = ref(false)
const errorMsg = ref('')

const pickerOpen = ref(false)
const pickerTarget = ref<'core' | 'program' | 'debug'>('core')

function openPicker(t: typeof pickerTarget.value) {
  pickerTarget.value = t
  pickerOpen.value = true
}

function onSelect(path: string) {
  if (pickerTarget.value === 'core') corePath.value = path
  else if (pickerTarget.value === 'program') programPath.value = path
  else debugPath.value = path
}

async function runAnalyze() {
  loading.value = true
  errorMsg.value = ''
  try {
    result.value = await apiRequest('/api/core-analyze', {
      body: {
        corePath: corePath.value,
        programPath: programPath.value,
        debugPath: debugPath.value,
      },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}
</script>

<template>
  <div class="space-y-4">
    <div class="glass-card p-4 space-y-3">
      <div class="flex items-center gap-2 font-semibold text-sm">
        <Activity class="w-4 h-4 text-rose-400" /> Linux Core Dump 深度剖析（真实 file / readelf / gdb 管线）
      </div>

      <div class="grid grid-cols-1 md:grid-cols-2 gap-3">
        <div class="flex items-center gap-2">
          <input v-model="corePath" class="tw-input flex-1 text-xs font-mono" placeholder="Core 转储文件路径（必填）..." />
          <button class="btn-secondary text-xs" @click="openPicker('core')">
            <FolderOpen class="w-3.5 h-3.5" /> 选择
          </button>
        </div>
        <div class="flex items-center gap-2">
          <input v-model="programPath" class="tw-input flex-1 text-xs font-mono" placeholder="对应 ELF 可执行文件路径（推荐）..." />
          <button class="btn-secondary text-xs" @click="openPicker('program')">
            <FolderOpen class="w-3.5 h-3.5" /> 选择
          </button>
        </div>
      </div>

      <div class="flex flex-wrap items-center gap-2">
        <input v-model="debugPath" class="tw-input flex-1 text-xs font-mono" placeholder="独立调试符号文件 .debug（可选）..." />
        <button class="btn-secondary text-xs" @click="openPicker('debug')">选择符号</button>
        <button class="btn-primary text-xs" :disabled="!corePath || loading" @click="runAnalyze">
          <Play class="w-3.5 h-3.5" /> {{ loading ? '剖析中...' : '开始崩溃剖析' }}
        </button>
      </div>
    </div>

    <div v-if="errorMsg" class="p-3 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
      {{ errorMsg }}
    </div>

    <template v-if="result">
      <div class="glass-card p-4 grid grid-cols-1 md:grid-cols-4 gap-3 text-xs">
        <div class="p-3 rounded-xl bg-[var(--bg-elevated)]">
          <div class="text-[var(--text-muted)]">崩溃信号</div>
          <div class="font-mono font-bold text-rose-400 text-sm mt-1">
            {{ result.signalToken || (result.signalCode ? `SIG ${result.signalCode}` : '未识别') }}
          </div>
        </div>
        <div class="p-3 rounded-xl bg-[var(--bg-elevated)]">
          <div class="text-[var(--text-muted)]">故障位置</div>
          <div class="font-mono font-medium mt-1 break-all">{{ result.place || '-' }}</div>
        </div>
        <div class="p-3 rounded-xl bg-[var(--bg-elevated)]">
          <div class="text-[var(--text-muted)]">可能原因</div>
          <div class="mt-1">{{ result.likely || result.fault || '-' }}</div>
        </div>
        <div class="p-3 rounded-xl bg-[var(--bg-elevated)]">
          <div class="text-[var(--text-muted)]">处置建议</div>
          <div class="mt-1 text-emerald-400">{{ result.advice || '-' }}</div>
        </div>
      </div>

      <div class="grid grid-cols-1 lg:grid-cols-2 gap-4">
        <div class="glass-card p-4 space-y-2.5">
          <div class="text-xs font-semibold">分析管线步骤明细</div>
          <div
            v-for="(s, i) in result.steps"
            :key="i"
            class="p-3 rounded-xl bg-[var(--bg-canvas)] border border-[var(--border-subtle)] text-xs space-y-1"
          >
            <div class="flex items-center justify-between">
              <span class="font-semibold">{{ s.heading }}</span>
              <span class="text-[11px] text-[var(--text-muted)]">{{ s.situation }}</span>
            </div>
            <div v-if="s.meaning" class="text-sky-400">{{ s.meaning }}</div>
            <pre v-if="s.excerpt" class="text-[11px] font-mono text-[var(--text-secondary)] overflow-x-auto max-h-32 mt-1">{{ s.excerpt }}</pre>
          </div>
        </div>

        <div class="glass-card p-4 space-y-2">
          <div class="text-xs font-semibold">完整诊断报告</div>
          <pre class="p-3 rounded-lg bg-[var(--bg-canvas)] border border-[var(--border-subtle)] font-mono text-xs overflow-x-auto max-h-[420px] whitespace-pre-wrap">{{ result.document }}</pre>
        </div>
      </div>
    </template>

    <FilePickerModal :open="pickerOpen" mode="file" @close="pickerOpen = false" @select="onSelect" />
  </div>
</template>
