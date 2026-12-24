<script setup lang="ts">
import { ref } from 'vue'
import { FolderOpen, Play, GitCompare, FileCode, GitMerge, FolderTree, Server, ArrowUpRight } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'
import FilePickerModal from '../components/FilePickerModal.vue'
import RemotePickerModal, { type RemoteConfig } from '../components/RemotePickerModal.vue'

type TabKey = 'text' | 'ini' | 'merge' | 'folder'
const activeTab = ref<TabKey>('text')

// Text & INI compare
const leftLabel = ref('左侧基准文本')
const rightLabel = ref('右侧目标文本')
const leftText = ref(`[server]\nhost = 127.0.0.1\nport = 8080\nworkers = 4\nlog_level = info\n\n[security]\nmode = strict\ndata_perm = 0700`)
const rightText = ref(`[server]\nhost = 127.0.0.1\nport = 8088\nworkers = 8\nlog_level = debug\nzero_cdn = true\n\n[security]\nmode = strict\ndata_perm = 0700`)
const ignoreWs = ref(false)
const ignoreCase = ref(false)
const textResult = ref<any>(null)
const iniResult = ref<any>(null)

// 3-Way merge
const mergeBase = ref(`host = 127.0.0.1\nport = 8080\nworkers = 4`)
const mergeLeft = ref(`host = 127.0.0.1\nport = 8088\nworkers = 4`)
const mergeRight = ref(`host = 127.0.0.1\nport = 8080\nworkers = 8`)
const mergeResult = ref<any>(null)

// Folder compare (Local <-> Local, Local <-> Remote, Remote <-> Remote)
const leftIsRemote = ref(false)
const rightIsRemote = ref(true)
const leftDir = ref('')
const rightDir = ref('')
const leftRemote = ref<RemoteConfig>({ host: '', port: 22, user: '', password: '', keyPath: '', remotePath: '' })
const rightRemote = ref<RemoteConfig>({ host: '', port: 22, user: '', password: '', keyPath: '', remotePath: '' })
const folderMode = ref<'md5' | 'sha256' | 'size'>('md5')
const folderResult = ref<any>(null)

const loading = ref(false)
const errorMsg = ref('')

// Local picker
const pickerOpen = ref(false)
const pickerMode = ref<'file' | 'dir'>('file')
const pickerTarget = ref<'leftFile' | 'rightFile' | 'leftDir' | 'rightDir'>('leftFile')

// Remote picker
const remoteOpen = ref(false)
const remoteMode = ref<'file' | 'dir'>('file')
const remoteTarget = ref<'leftFile' | 'rightFile' | 'leftDir' | 'rightDir'>('rightFile')
const remoteInitial = ref<Partial<RemoteConfig> | undefined>(undefined)

function openLocalPicker(target: typeof pickerTarget.value, mode: 'file' | 'dir') {
  pickerTarget.value = target
  pickerMode.value = mode
  pickerOpen.value = true
}

function openRemotePicker(target: typeof remoteTarget.value, mode: 'file' | 'dir') {
  remoteTarget.value = target
  remoteMode.value = mode
  remoteInitial.value = target === 'leftDir' ? leftRemote.value : target === 'rightDir' ? rightRemote.value : undefined
  remoteOpen.value = true
}

async function onLocalSelect(path: string) {
  if (pickerTarget.value === 'leftDir') {
    leftDir.value = path
    return
  }
  if (pickerTarget.value === 'rightDir') {
    rightDir.value = path
    return
  }
  loading.value = true
  errorMsg.value = ''
  try {
    const res = await apiRequest<{ content: string; path: string }>('/api/fs/read', { body: { path } })
    if (pickerTarget.value === 'leftFile') {
      leftText.value = res.content
      leftLabel.value = res.path
    } else {
      rightText.value = res.content
      rightLabel.value = res.path
    }
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function onRemoteSelect(cfg: RemoteConfig) {
  if (remoteTarget.value === 'leftDir') {
    leftRemote.value = { ...cfg }
    leftIsRemote.value = true
    return
  }
  if (remoteTarget.value === 'rightDir') {
    rightRemote.value = { ...cfg }
    rightIsRemote.value = true
    return
  }
  loading.value = true
  errorMsg.value = ''
  try {
    const res = await apiRequest<{ content: string; label: string }>('/api/remote/read', { body: cfg })
    if (remoteTarget.value === 'leftFile') {
      leftText.value = res.content
      leftLabel.value = res.label
    } else {
      rightText.value = res.content
      rightLabel.value = res.label
    }
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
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
    folderResult.value = await apiRequest('/api/remote/compare-folder', {
      body: {
        leftIsRemote: leftIsRemote.value,
        leftLocalDir: leftDir.value,
        leftRemote: leftRemote.value,
        rightIsRemote: rightIsRemote.value,
        rightLocalDir: rightDir.value,
        rightRemote: rightRemote.value,
        mode: folderMode.value,
      },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function inspectFolderEntryDiff(entry: any) {
  if (entry.isDir) return
  loading.value = true
  errorMsg.value = ''
  try {
    const joinPath = (base: string, rel: string) => (base.endsWith('/') ? base + rel : `${base}/${rel}`)
    const loadSide = async (isRemote: boolean, localBase: string, remoteCfg: RemoteConfig, exists: boolean) => {
      if (!exists) return { text: '', label: '(缺失)' }
      if (isRemote) {
        const full = joinPath(remoteCfg.remotePath, entry.relPath)
        const r = await apiRequest<{ content: string; label: string }>('/api/remote/read', {
          body: { ...remoteCfg, remotePath: full },
        })
        return { text: r.content, label: r.label }
      }
      const full = joinPath(localBase, entry.relPath)
      const r = await apiRequest<{ content: string; path: string }>('/api/fs/read', { body: { path: full } })
      return { text: r.content, label: r.path }
    }

    const [l, r] = await Promise.all([
      loadSide(leftIsRemote.value, leftDir.value, leftRemote.value, entry.leftExists),
      loadSide(rightIsRemote.value, rightDir.value, rightRemote.value, entry.rightExists),
    ])
    leftText.value = l.text
    leftLabel.value = l.label
    rightText.value = r.text
    rightLabel.value = r.label
    activeTab.value = 'text'
    await runTextCompare()
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

function remoteSummary(cfg: RemoteConfig): string {
  if (!cfg.host) return '点击右侧「连接远程目录」配置 SSH...'
  const u = cfg.user ? `${cfg.user}@` : ''
  return `ssh://${u}${cfg.host}:${cfg.port}${cfg.remotePath}`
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
    <!-- Top Segmented Tabs -->
    <div class="glass-card p-3 flex flex-wrap items-center justify-between gap-3">
      <div class="inline-flex p-1 rounded-xl bg-[var(--bg-input)] border border-[var(--border-subtle)] gap-1">
        <button
          v-for="tab in [
            { id: 'text', label: '文本对比（本地/远程）', icon: GitCompare },
            { id: 'ini', label: 'INI 语义对比', icon: FileCode },
            { id: 'merge', label: '三方合并', icon: GitMerge },
            { id: 'folder', label: '文件夹对比（支持 SSH 远程）', icon: FolderTree },
          ]"
          :key="tab.id"
          class="px-3 py-1.5 rounded-lg text-xs font-medium inline-flex items-center gap-1.5 cursor-pointer transition-all"
          :class="
            activeTab === tab.id
              ? 'bg-gradient-to-r from-sky-500/20 to-indigo-500/20 text-sky-400 ring-1 ring-sky-400/35'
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

    <div v-if="errorMsg" class="p-3.5 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
      {{ errorMsg }}
    </div>

    <!-- Text / INI Inputs -->
    <div v-if="activeTab === 'text' || activeTab === 'ini'" class="grid grid-cols-1 lg:grid-cols-2 gap-3.5">
      <div class="code-window">
        <div class="code-window-bar text-xs gap-2">
          <span class="font-mono text-[11px] text-[var(--text-secondary)] truncate">{{ leftLabel }}</span>
          <div class="flex items-center gap-1.5 shrink-0">
            <button class="btn-secondary !py-1 !px-2 text-[11px]" @click="openLocalPicker('leftFile', 'file')">
              <FolderOpen class="w-3 h-3" /> 本地文件
            </button>
            <button class="btn-secondary !py-1 !px-2 text-[11px] !text-sky-400" @click="openRemotePicker('leftFile', 'file')">
              <Server class="w-3 h-3" /> 远程 SSH
            </button>
          </div>
        </div>
        <textarea v-model="leftText" rows="7" spellcheck="false" class="w-full bg-[var(--bg-input)] p-3 font-mono text-xs outline-none resize-y" />
      </div>

      <div class="code-window">
        <div class="code-window-bar text-xs gap-2">
          <span class="font-mono text-[11px] text-[var(--text-secondary)] truncate">{{ rightLabel }}</span>
          <div class="flex items-center gap-1.5 shrink-0">
            <button class="btn-secondary !py-1 !px-2 text-[11px]" @click="openLocalPicker('rightFile', 'file')">
              <FolderOpen class="w-3 h-3" /> 本地文件
            </button>
            <button class="btn-secondary !py-1 !px-2 text-[11px] !text-sky-400" @click="openRemotePicker('rightFile', 'file')">
              <Server class="w-3 h-3" /> 远程 SSH
            </button>
          </div>
        </div>
        <textarea v-model="rightText" rows="7" spellcheck="false" class="w-full bg-[var(--bg-input)] p-3 font-mono text-xs outline-none resize-y" />
      </div>
    </div>

    <!-- Text Diff Output -->
    <div v-if="activeTab === 'text' && textResult" class="code-window">
      <div class="code-window-bar flex-wrap gap-3 text-xs">
        <span class="font-semibold">相似度 {{ textResult.similarity }}%</span>
        <div class="flex items-center gap-2">
          <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">相同 {{ textResult.equalCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">变更 {{ textResult.changedCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">仅左 {{ textResult.leftOnlyCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">仅右 {{ textResult.rightOnlyCount }}</span>
        </div>
      </div>
      <div class="overflow-x-auto max-h-[440px] overflow-y-auto font-mono text-xs bg-[var(--bg-input)]">
        <table class="w-full border-collapse">
          <tbody>
            <tr
              v-for="(row, idx) in textResult.rows"
              :key="idx"
              class="border-b border-[var(--border-subtle)]/40"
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
    <div v-if="activeTab === 'ini' && iniResult" class="code-window">
      <div class="code-window-bar text-xs">
        <span class="font-semibold">INI 语义对比结果</span>
        <div class="flex items-center gap-2">
          <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">相同 {{ iniResult.equalCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">差异 {{ iniResult.changedCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">仅左 {{ iniResult.leftOnlyCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">仅右 {{ iniResult.rightOnlyCount }}</span>
        </div>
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
              <td class="px-3 py-1.5">{{ e.kind }}</td>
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
      <div v-if="mergeResult" class="code-window">
        <div class="code-window-bar text-xs">
          <span>合并结果</span>
          <div class="flex items-center gap-2">
            <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">自动合并 {{ mergeResult.autoMergedCount }}</span>
            <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">冲突 {{ mergeResult.conflictCount }}</span>
          </div>
        </div>
        <pre class="p-4 font-mono text-xs overflow-x-auto">{{ mergeResult.mergedText }}</pre>
      </div>
    </div>

    <!-- Folder Compare (Local <-> Local / Local <-> Remote / Remote <-> Remote) -->
    <div v-if="activeTab === 'folder'" class="space-y-4">
      <div class="grid grid-cols-1 lg:grid-cols-2 gap-3.5">
        <!-- Left Side -->
        <div class="glass-card p-4 space-y-3">
          <div class="flex items-center justify-between">
            <span class="text-xs font-semibold">左侧目录</span>
            <div class="inline-flex p-0.5 rounded-lg bg-[var(--bg-input)] border border-[var(--border-subtle)] text-[11px]">
              <button
                class="px-2.5 py-1 rounded-md cursor-pointer"
                :class="!leftIsRemote ? 'bg-sky-500/20 text-sky-400 font-medium' : 'text-[var(--text-muted)]'"
                @click="leftIsRemote = false"
              >
                本地目录
              </button>
              <button
                class="px-2.5 py-1 rounded-md cursor-pointer"
                :class="leftIsRemote ? 'bg-violet-500/20 text-violet-300 font-medium' : 'text-[var(--text-muted)]'"
                @click="leftIsRemote = true"
              >
                远程 SSH
              </button>
            </div>
          </div>

          <div v-if="!leftIsRemote" class="flex items-center gap-2">
            <input v-model="leftDir" class="tw-input flex-1 text-xs font-mono" placeholder="本地目录绝对路径..." />
            <button class="btn-secondary text-xs" @click="openLocalPicker('leftDir', 'dir')">浏览</button>
          </div>
          <div v-else class="flex items-center gap-2">
            <div class="tw-input flex-1 text-xs font-mono truncate text-[var(--text-secondary)]">
              {{ remoteSummary(leftRemote) }}
            </div>
            <button class="btn-secondary text-xs !text-violet-300" @click="openRemotePicker('leftDir', 'dir')">
              <Server class="w-3.5 h-3.5" /> 连接远程目录
            </button>
          </div>
        </div>

        <!-- Right Side -->
        <div class="glass-card p-4 space-y-3">
          <div class="flex items-center justify-between">
            <span class="text-xs font-semibold">右侧目录</span>
            <div class="inline-flex p-0.5 rounded-lg bg-[var(--bg-input)] border border-[var(--border-subtle)] text-[11px]">
              <button
                class="px-2.5 py-1 rounded-md cursor-pointer"
                :class="!rightIsRemote ? 'bg-sky-500/20 text-sky-400 font-medium' : 'text-[var(--text-muted)]'"
                @click="rightIsRemote = false"
              >
                本地目录
              </button>
              <button
                class="px-2.5 py-1 rounded-md cursor-pointer"
                :class="rightIsRemote ? 'bg-violet-500/20 text-violet-300 font-medium' : 'text-[var(--text-muted)]'"
                @click="rightIsRemote = true"
              >
                远程 SSH
              </button>
            </div>
          </div>

          <div v-if="!rightIsRemote" class="flex items-center gap-2">
            <input v-model="rightDir" class="tw-input flex-1 text-xs font-mono" placeholder="本地目录绝对路径..." />
            <button class="btn-secondary text-xs" @click="openLocalPicker('rightDir', 'dir')">浏览</button>
          </div>
          <div v-else class="flex items-center gap-2">
            <div class="tw-input flex-1 text-xs font-mono truncate text-[var(--text-secondary)]">
              {{ remoteSummary(rightRemote) }}
            </div>
            <button class="btn-secondary text-xs !text-violet-300" @click="openRemotePicker('rightDir', 'dir')">
              <Server class="w-3.5 h-3.5" /> 连接远程目录
            </button>
          </div>
        </div>
      </div>

      <div class="flex items-center gap-3">
        <select v-model="folderMode" class="tw-select text-xs">
          <option value="md5">内容 MD5 校验（推荐）</option>
          <option value="sha256">内容 SHA-256 校验</option>
          <option value="size">大小与修改时间（极速）</option>
        </select>
        <button class="btn-primary text-xs" :disabled="loading" @click="runFolderCompare">
          <FolderTree class="w-3.5 h-3.5" /> {{ loading ? '正在比对目录...' : '开始递归对比' }}
        </button>
      </div>

      <div v-if="folderResult" class="code-window">
        <div class="code-window-bar flex-wrap gap-2 text-xs">
          <div class="flex items-center gap-2">
            <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">相同 {{ folderResult.sameCount }}</span>
            <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">差异 {{ folderResult.diffCount }}</span>
            <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">仅左 {{ folderResult.leftOnlyCount }}</span>
            <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">仅右 {{ folderResult.rightOnlyCount }}</span>
          </div>
          <span class="text-[var(--text-muted)] font-mono">{{ folderResult.elapsedMs }} ms · 点击任意文件行可直达文本 Diff</span>
        </div>
        <div class="max-h-[420px] overflow-y-auto bg-[var(--bg-input)]">
          <table class="w-full text-xs text-left font-mono">
            <thead class="bg-[var(--bg-elevated)] text-[var(--text-muted)]">
              <tr>
                <th class="px-3 py-2">相对路径</th>
                <th class="px-3 py-2">状态</th>
                <th class="px-3 py-2">左大小</th>
                <th class="px-3 py-2">右大小</th>
                <th class="px-3 py-2 text-right">操作</th>
              </tr>
            </thead>
            <tbody class="divide-y divide-[var(--border-subtle)]/60">
              <tr
                v-for="e in folderResult.entries"
                :key="e.relPath"
                class="hover:bg-sky-500/10 transition-colors"
                :class="!e.isDir ? 'cursor-pointer' : ''"
                @click="!e.isDir && inspectFolderEntryDiff(e)"
              >
                <td class="px-3 py-1.5">{{ e.relPath }}{{ e.isDir ? '/' : '' }}</td>
                <td class="px-3 py-1.5">
                  <span
                    class="px-2 py-0.5 rounded-full text-[10px]"
                    :class="{
                      'bg-emerald-500/15 text-emerald-400': e.status === 'same',
                      'bg-amber-500/15 text-amber-400': e.status === 'different' || e.status === 'left_newer' || e.status === 'right_newer',
                      'bg-rose-500/15 text-rose-400': e.status === 'left_only',
                      'bg-sky-500/15 text-sky-400': e.status === 'right_only',
                    }"
                  >
                    {{ e.status }}
                  </span>
                </td>
                <td class="px-3 py-1.5">{{ e.leftSize }}</td>
                <td class="px-3 py-1.5">{{ e.rightSize }}</td>
                <td class="px-3 py-1.5 text-right">
                  <span v-if="!e.isDir" class="inline-flex items-center gap-1 text-sky-400 text-[11px]">
                    对比内容 <ArrowUpRight class="w-3 h-3" />
                  </span>
                </td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>

    <FilePickerModal :open="pickerOpen" :mode="pickerMode" @close="pickerOpen = false" @select="onLocalSelect" />
    <RemotePickerModal
      :open="remoteOpen"
      :mode="remoteMode"
      :initial="remoteInitial"
      @close="remoteOpen = false"
      @select="onRemoteSelect"
    />
  </div>
</template>
