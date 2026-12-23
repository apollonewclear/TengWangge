<script setup lang="ts">
import { ref } from 'vue'
import { FolderOpen, Play, GitCompare, FileCode, GitMerge, FolderTree } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'
import FilePickerModal from '../components/FilePickerModal.vue'

type TabKey = 'text' | 'ini' | 'merge' | 'folder'
const activeTab = ref<TabKey>('text')

// Text compare
const leftText = ref(`[server]\nhost = 127.0.0.1\nport = 8080\nworkers = 4\nlog_level = info\n\n[security]\nmode = strict\ndata_perm = 0700`)
const rightText = ref(`[server]\nhost = 127.0.0.1\nport = 8088\nworkers = 8\nlog_level = debug\nzero_cdn = true\n\n[security]\nmode = strict\ndata_perm = 0700`)
const ignoreWs = ref(false)
const ignoreCase = ref(false)
const textResult = ref<any>(null)

// INI compare
const iniResult = ref<any>(null)

// 3-Way merge
const mergeBase = ref(`host = 127.0.0.1\nport = 8080\nworkers = 4`)
const mergeLeft = ref(`host = 127.0.0.1\nport = 8088\nworkers = 4`)
const mergeRight = ref(`host = 127.0.0.1\nport = 8080\nworkers = 8`)
const mergeResult = ref<any>(null)

// Folder compare
const leftDir = ref('')
const rightDir = ref('')
const folderMode = ref<'md5' | 'sha256' | 'size'>('md5')
const folderResult = ref<any>(null)

const loading = ref(false)
const errorMsg = ref('')

// File picker state
const pickerOpen = ref(false)
const pickerMode = ref<'file' | 'dir'>('file')
const pickerTarget = ref<'leftFile' | 'rightFile' | 'leftDir' | 'rightDir'>('leftFile')

function openPicker(target: typeof pickerTarget.value, mode: 'file' | 'dir') {
  pickerTarget.value = target
  pickerMode.value = mode
  pickerOpen.value = true
}

async function onPickerSelect(path: string) {
  if (pickerTarget.value === 'leftDir') {
    leftDir.value = path
    return
  }
  if (pickerTarget.value === 'rightDir') {
    rightDir.value = path
    return
  }
  try {
    const res = await apiRequest<{ content: string }>('/api/fs/read', { body: { path } })
    if (pickerTarget.value === 'leftFile') leftText.value = res.content
    else rightText.value = res.content
  } catch (e: any) {
    errorMsg.value = e.message
  }
}

async function runTextCompare() {
  loading.value = true
  errorMsg.value = ''
  try {
    textResult.value = await apiRequest('/api/compare/text', {
      body: {
        left: leftText.value,
        right: rightText.value,
        ignoreWhitespace: ignoreWs.value,
        ignoreCase: ignoreCase.value,
      },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function runIniCompare() {
  loading.value = true
  errorMsg.value = ''
  try {
    iniResult.value = await apiRequest('/api/compare/ini', {
      body: { left: leftText.value, right: rightText.value, ignoreCase: ignoreCase.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function runMerge() {
  loading.value = true
  errorMsg.value = ''
  try {
    mergeResult.value = await apiRequest('/api/compare/merge', {
      body: { base: mergeBase.value, left: mergeLeft.value, right: mergeRight.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function runFolderCompare() {
  loading.value = true
  errorMsg.value = ''
  try {
    folderResult.value = await apiRequest('/api/compare/folder', {
      body: { leftDir: leftDir.value, rightDir: rightDir.value, mode: folderMode.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

function renderSpans(text: string, spans?: Array<{ start: number; length: number }>) {
  if (!spans?.length) return [{ text, hit: false }]
  const segs: Array<{ text: string; hit: boolean }> = []
  let pos = 0
  for (const sp of spans) {
    if (sp.start > pos) segs.push({ text: text.slice(pos, sp.start), hit: false })
    segs.push({ text: text.slice(sp.start, sp.start + sp.length), hit: true })
    pos = sp.start + sp.length
  }
  if (pos < text.length) segs.push({ text: text.slice(pos), hit: false })
  return segs
}
</script>

<template>
  <div class="space-y-4">
    <!-- Sub-tabs -->
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div class="inline-flex p-1 rounded-xl bg-[var(--bg-surface)] border border-[var(--border-subtle)] gap-1">
        <button
          v-for="tab in [
            { id: 'text', label: '文本对比', icon: GitCompare },
            { id: 'ini', label: 'INI 语义对比', icon: FileCode },
            { id: 'merge', label: '三方合并', icon: GitMerge },
            { id: 'folder', label: '文件夹对比', icon: FolderTree },
          ]"
          :key="tab.id"
          class="px-3 py-1.5 rounded-lg text-xs font-medium inline-flex items-center gap-1.5 cursor-pointer transition-colors"
          :class="
            activeTab === tab.id
              ? 'bg-sky-500/15 text-sky-400 border border-sky-500/30'
              : 'text-[var(--text-secondary)] hover:text-[var(--text-primary)]'
          "
          @click="activeTab = tab.id as TabKey"
        >
          <component :is="tab.icon" class="w-3.5 h-3.5" />
          {{ tab.label }}
        </button>
      </div>

      <div v-if="activeTab === 'text' || activeTab === 'ini'" class="flex items-center gap-3 text-xs">
        <label class="inline-flex items-center gap-1.5 cursor-pointer">
          <input v-model="ignoreWs" type="checkbox" class="accent-sky-400" /> 忽略空白
        </label>
        <label class="inline-flex items-center gap-1.5 cursor-pointer">
          <input v-model="ignoreCase" type="checkbox" class="accent-sky-400" /> 忽略大小写
        </label>
        <button
          class="btn-primary text-xs"
          :disabled="loading"
          @click="activeTab === 'text' ? runTextCompare() : runIniCompare()"
        >
          <Play class="w-3.5 h-3.5" /> 开始对比
        </button>
      </div>
    </div>

    <div v-if="errorMsg" class="p-3 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
      {{ errorMsg }}
    </div>

    <!-- Text / INI Inputs -->
    <div v-if="activeTab === 'text' || activeTab === 'ini'" class="grid grid-cols-1 lg:grid-cols-2 gap-3">
      <div class="glass-card p-3 space-y-2">
        <div class="flex items-center justify-between text-xs">
          <span class="font-medium text-[var(--text-secondary)]">左侧基准文本</span>
          <button class="btn-secondary !py-1 text-[11px]" @click="openPicker('leftFile', 'file')">
            <FolderOpen class="w-3 h-3" /> 加载宿主机文件
          </button>
        </div>
        <textarea v-model="leftText" rows="7" class="tw-textarea w-full font-mono text-xs resize-y" />
      </div>
      <div class="glass-card p-3 space-y-2">
        <div class="flex items-center justify-between text-xs">
          <span class="font-medium text-[var(--text-secondary)]">右侧目标文本</span>
          <button class="btn-secondary !py-1 text-[11px]" @click="openPicker('rightFile', 'file')">
            <FolderOpen class="w-3 h-3" /> 加载宿主机文件
          </button>
        </div>
        <textarea v-model="rightText" rows="7" class="tw-textarea w-full font-mono text-xs resize-y" />
      </div>
    </div>

    <!-- Text Diff Output -->
    <div v-if="activeTab === 'text' && textResult" class="glass-card overflow-hidden">
      <div class="flex flex-wrap items-center gap-3 px-4 py-2.5 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] text-xs">
        <span class="font-semibold">相似度 {{ textResult.similarity }}%</span>
        <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">相同 {{ textResult.equalCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">变更 {{ textResult.changedCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">仅左 {{ textResult.leftOnlyCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">仅右 {{ textResult.rightOnlyCount }}</span>
      </div>
      <div class="overflow-x-auto max-h-[420px] overflow-y-auto font-mono text-xs">
        <table class="w-full border-collapse">
          <tbody>
            <tr
              v-for="(row, idx) in textResult.rows"
              :key="idx"
              class="border-b border-[var(--border-subtle)]/50"
              :class="{
                'bg-amber-500/10': row.kind === 'changed',
                'bg-rose-500/10': row.kind === 'left',
                'bg-emerald-500/10': row.kind === 'right',
              }"
            >
              <td class="w-10 px-2 py-1 text-right text-[var(--text-muted)] select-none border-r border-[var(--border-subtle)]">
                {{ row.leftLineNo > 0 ? row.leftLineNo : '' }}
              </td>
              <td class="w-1/2 px-2.5 py-1 whitespace-pre-wrap break-all border-r border-[var(--border-subtle)]">
                <template v-for="(s, si) in renderSpans(row.leftText, row.leftSpans)" :key="si">
                  <mark v-if="s.hit" class="bg-rose-500/35 text-inherit rounded px-0.5">{{ s.text }}</mark>
                  <template v-else>{{ s.text }}</template>
                </template>
              </td>
              <td class="w-10 px-2 py-1 text-right text-[var(--text-muted)] select-none border-r border-[var(--border-subtle)]">
                {{ row.rightLineNo > 0 ? row.rightLineNo : '' }}
              </td>
              <td class="w-1/2 px-2.5 py-1 whitespace-pre-wrap break-all">
                <template v-for="(s, si) in renderSpans(row.rightText, row.rightSpans)" :key="si">
                  <mark v-if="s.hit" class="bg-emerald-500/35 text-inherit rounded px-0.5">{{ s.text }}</mark>
                  <template v-else>{{ s.text }}</template>
                </template>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>

    <!-- INI Diff Output -->
    <div v-if="activeTab === 'ini' && iniResult" class="glass-card overflow-hidden">
      <div class="flex items-center gap-3 px-4 py-2.5 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] text-xs">
        <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">相同 {{ iniResult.equalCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">差异 {{ iniResult.changedCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">仅左 {{ iniResult.leftOnlyCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">仅右 {{ iniResult.rightOnlyCount }}</span>
      </div>
      <div class="overflow-x-auto max-h-[380px] overflow-y-auto">
        <table class="w-full text-xs text-left font-mono">
          <thead class="bg-[var(--bg-elevated)] text-[var(--text-muted)]">
            <tr>
              <th class="px-3 py-2">节 [Section]</th>
              <th class="px-3 py-2">键 Key</th>
              <th class="px-3 py-2">左侧值</th>
              <th class="px-3 py-2">右侧值</th>
              <th class="px-3 py-2">状态</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-[var(--border-subtle)]">
            <tr v-for="(e, idx) in iniResult.entries" :key="idx">
              <td class="px-3 py-1.5 text-sky-400">{{ e.section || '(全局)' }}</td>
              <td class="px-3 py-1.5 font-medium">{{ e.key }}</td>
              <td class="px-3 py-1.5">{{ e.leftValue }}</td>
              <td class="px-3 py-1.5">{{ e.rightValue }}</td>
              <td class="px-3 py-1.5">
                <span
                  class="px-2 py-0.5 rounded-full text-[11px]"
                  :class="{
                    'bg-emerald-500/15 text-emerald-400': e.kind === 'equal',
                    'bg-amber-500/15 text-amber-400': e.kind === 'changed',
                    'bg-rose-500/15 text-rose-400': e.kind === 'left',
                    'bg-sky-500/15 text-sky-400': e.kind === 'right',
                  }"
                >
                  {{ e.kind }}
                </span>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>

    <!-- 3-Way Merge -->
    <div v-if="activeTab === 'merge'" class="space-y-3">
      <div class="grid grid-cols-1 lg:grid-cols-3 gap-3">
        <div class="glass-card p-3 space-y-1.5">
          <div class="text-xs font-medium text-[var(--text-secondary)]">共同基线 (Base)</div>
          <textarea v-model="mergeBase" rows="6" class="tw-textarea w-full font-mono text-xs" />
        </div>
        <div class="glass-card p-3 space-y-1.5">
          <div class="text-xs font-medium text-sky-400">左侧分支 (Left)</div>
          <textarea v-model="mergeLeft" rows="6" class="tw-textarea w-full font-mono text-xs" />
        </div>
        <div class="glass-card p-3 space-y-1.5">
          <div class="text-xs font-medium text-violet-400">右侧分支 (Right)</div>
          <textarea v-model="mergeRight" rows="6" class="tw-textarea w-full font-mono text-xs" />
        </div>
      </div>
      <button class="btn-primary text-xs" :disabled="loading" @click="runMerge">
        <GitMerge class="w-3.5 h-3.5" /> 执行三方自动合并
      </button>
      <div v-if="mergeResult" class="glass-card p-4 space-y-2">
        <div class="flex items-center gap-3 text-xs">
          <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">
            自动合并 {{ mergeResult.autoMergedCount }} 处
          </span>
          <span
            class="px-2 py-0.5 rounded-full"
            :class="
              mergeResult.conflictCount > 0
                ? 'bg-rose-500/15 text-rose-400'
                : 'bg-sky-500/15 text-sky-400'
            "
          >
            冲突 {{ mergeResult.conflictCount }} 处
          </span>
        </div>
        <pre class="p-3 rounded-lg bg-[var(--bg-canvas)] border border-[var(--border-subtle)] font-mono text-xs overflow-x-auto">{{ mergeResult.mergedText }}</pre>
      </div>
    </div>

    <!-- Folder Compare -->
    <div v-if="activeTab === 'folder'" class="space-y-3">
      <div class="glass-card p-4 space-y-3">
        <div class="grid grid-cols-1 md:grid-cols-2 gap-3">
          <div class="flex items-center gap-2">
            <input v-model="leftDir" class="tw-input flex-1 text-xs font-mono" placeholder="左侧目录绝对路径..." />
            <button class="btn-secondary text-xs" @click="openPicker('leftDir', 'dir')">浏览</button>
          </div>
          <div class="flex items-center gap-2">
            <input v-model="rightDir" class="tw-input flex-1 text-xs font-mono" placeholder="右侧目录绝对路径..." />
            <button class="btn-secondary text-xs" @click="openPicker('rightDir', 'dir')">浏览</button>
          </div>
        </div>
        <div class="flex items-center gap-3">
          <select v-model="folderMode" class="tw-select text-xs">
            <option value="md5">内容 MD5 校验</option>
            <option value="sha256">内容 SHA-256 校验</option>
            <option value="size">大小与修改时间</option>
          </select>
          <button class="btn-primary text-xs" :disabled="loading" @click="runFolderCompare">
            <FolderTree class="w-3.5 h-3.5" /> 递归对比目录
          </button>
        </div>
      </div>

      <div v-if="folderResult" class="glass-card overflow-hidden">
        <div class="flex flex-wrap items-center gap-3 px-4 py-2.5 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] text-xs">
          <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">相同 {{ folderResult.sameCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">差异 {{ folderResult.diffCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">仅左 {{ folderResult.leftOnlyCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">仅右 {{ folderResult.rightOnlyCount }}</span>
          <span class="text-[var(--text-muted)] ml-auto font-mono">{{ folderResult.elapsedMs }} ms</span>
        </div>
        <div class="max-h-[380px] overflow-y-auto">
          <table class="w-full text-xs text-left font-mono">
            <thead class="bg-[var(--bg-elevated)] text-[var(--text-muted)]">
              <tr>
                <th class="px-3 py-2">相对路径</th>
                <th class="px-3 py-2">状态</th>
                <th class="px-3 py-2">左大小</th>
                <th class="px-3 py-2">右大小</th>
              </tr>
            </thead>
            <tbody class="divide-y divide-[var(--border-subtle)]">
              <tr v-for="e in folderResult.entries" :key="e.relPath">
                <td class="px-3 py-1.5">{{ e.relPath }}</td>
                <td class="px-3 py-1.5">{{ e.status }}</td>
                <td class="px-3 py-1.5">{{ e.leftSize }}</td>
                <td class="px-3 py-1.5">{{ e.rightSize }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>

    <FilePickerModal
      :open="pickerOpen"
      :mode="pickerMode"
      @close="pickerOpen = false"
      @select="onPickerSelect"
    />
  </div>
</template>
