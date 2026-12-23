<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { FileCode2, FolderOpen, CheckCircle2, XCircle, Sparkles } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'
import FilePickerModal from '../components/FilePickerModal.vue'
import TreeNodeItem, { type AstNode } from '../components/TreeNodeItem.vue'

const format = ref<'auto' | 'json' | 'xml' | 'ini'>('auto')
const content = ref(`{
  "product": "TengWangge",
  "version": "2.1.1",
  "offlineOnly": true,
  "modules": 8,
  "security": {
    "bindHost": "127.0.0.1",
    "dataDirMode": "0700",
    "tokenAuth": true
  }
}`)
const parseRes = ref<{
  ok: boolean
  notation: string
  message: string
  line: number
  column: number
  tree?: AstNode
  formatted?: string
} | null>(null)
const loading = ref(false)
const pickerOpen = ref(false)

async function runParse() {
  loading.value = true
  try {
    parseRes.value = await apiRequest('/api/param-check/parse', {
      body: { content: content.value, format: format.value },
    })
  } catch (e: any) {
    parseRes.value = {
      ok: false,
      notation: format.value.toUpperCase(),
      message: e.message,
      line: 1,
      column: 1,
    }
  } finally {
    loading.value = false
  }
}

function applyFormat() {
  if (parseRes.value?.formatted) {
    content.value = parseRes.value.formatted
  }
}

async function onFileSelected(path: string) {
  try {
    const res = await apiRequest<{ content: string }>('/api/fs/read', { body: { path } })
    content.value = res.content
    await runParse()
  } catch {
    // ignore
  }
}

onMounted(runParse)
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div class="flex items-center gap-2">
        <FileCode2 class="w-4 h-4 text-cyan-400" />
        <span class="font-semibold text-sm">参数文件结构化校验（JSON / XML / INI）</span>
      </div>
      <div class="flex items-center gap-2">
        <select v-model="format" class="tw-select text-xs" @change="runParse">
          <option value="auto">自动识别格式</option>
          <option value="json">JSON</option>
          <option value="xml">XML</option>
          <option value="ini">INI</option>
        </select>
        <button class="btn-secondary text-xs" @click="pickerOpen = true">
          <FolderOpen class="w-3.5 h-3.5" /> 加载文件
        </button>
        <button
          class="btn-secondary text-xs"
          :disabled="!parseRes?.formatted"
          @click="applyFormat"
        >
          <Sparkles class="w-3.5 h-3.5 text-cyan-400" /> 规范化排版
        </button>
        <button class="btn-primary text-xs" :disabled="loading" @click="runParse">立即校验</button>
      </div>
    </div>

    <!-- Status Banner -->
    <div
      v-if="parseRes"
      class="px-4 py-2.5 rounded-xl border text-xs flex items-center justify-between"
      :class="
        parseRes.ok
          ? 'bg-emerald-500/10 border-emerald-500/30 text-emerald-400'
          : 'bg-rose-500/10 border-rose-500/30 text-rose-400'
      "
    >
      <div class="flex items-center gap-2">
        <CheckCircle2 v-if="parseRes.ok" class="w-4 h-4 shrink-0" />
        <XCircle v-else class="w-4 h-4 shrink-0" />
        <span>
          <template v-if="parseRes.ok">语法校验通过 · 识别格式：{{ parseRes.notation }}</template>
          <template v-else>第 {{ parseRes.line }} 行第 {{ parseRes.column }} 列错误：{{ parseRes.message }}</template>
        </span>
      </div>
      <span class="font-mono text-[11px] opacity-80">{{ parseRes.notation }}</span>
    </div>

    <div class="grid grid-cols-1 lg:grid-cols-2 gap-4">
      <div class="glass-card p-3 flex flex-col gap-2">
        <div class="text-xs font-medium text-[var(--text-secondary)]">参数源码编辑器</div>
        <textarea
          v-model="content"
          rows="18"
          spellcheck="false"
          class="tw-textarea w-full flex-1 font-mono text-xs leading-relaxed"
        />
      </div>

      <div class="glass-card p-3 flex flex-col gap-2">
        <div class="text-xs font-medium text-[var(--text-secondary)]">可视化 AST 结构树</div>
        <div class="flex-1 overflow-y-auto max-h-[430px] rounded-lg bg-[var(--bg-canvas)] border border-[var(--border-subtle)] p-2">
          <TreeNodeItem v-if="parseRes?.tree" :node="parseRes.tree" :depth="0" />
          <div v-else class="py-12 text-center text-xs text-[var(--text-muted)]">
            请修正左侧语法错误以生成结构树
          </div>
        </div>
      </div>
    </div>

    <FilePickerModal :open="pickerOpen" mode="file" @close="pickerOpen = false" @select="onFileSelected" />
  </div>
</template>
