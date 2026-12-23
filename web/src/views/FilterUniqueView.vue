<script setup lang="ts">
import { computed, ref } from 'vue'
import { Filter, FolderOpen, Search, Trash2, AlertTriangle } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'
import FilePickerModal from '../components/FilePickerModal.vue'

const rootPath = ref('')
const termsText = ref('tmp\nbak\nold')
const scanRes = ref<any>(null)
const onlyMatched = ref(true)
const selectedPaths = ref<string[]>([])
const loading = ref(false)
const errorMsg = ref('')
const infoMsg = ref('')
const pickerOpen = ref(false)

const visibleFiles = computed(() => {
  const list = scanRes.value?.files || []
  return onlyMatched.value ? list.filter((f: any) => f.matched) : list
})

async function runScan() {
  loading.value = true
  errorMsg.value = ''
  infoMsg.value = ''
  selectedPaths.value = []
  try {
    scanRes.value = await apiRequest('/api/filter-unique/scan', {
      body: { rootPath: rootPath.value, terms: termsText.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

function toggleSelectAllMatched() {
  const matched = (scanRes.value?.files || []).filter((f: any) => f.matched).map((f: any) => f.absolutePath)
  selectedPaths.value = selectedPaths.value.length === matched.length ? [] : matched
}

async function removeSelected() {
  if (!selectedPaths.value.length) return
  if (!window.confirm(`确认安全删除选中的 ${selectedPaths.value.length} 个文件？（不跟随符号链接目录，不可撤销）`)) {
    return
  }
  loading.value = true
  errorMsg.value = ''
  try {
    const res = await apiRequest<{ removedCount: number }>('/api/filter-unique/remove', {
      body: { rootPath: scanRes.value.rootPath, paths: selectedPaths.value },
    })
    infoMsg.value = `已安全清理 ${res.removedCount} 个文件`
    await runScan()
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
        <Filter class="w-4 h-4 text-amber-400" /> 目录树关键字筛选与安全清理（拦截越界与软链目录）
      </div>

      <div class="flex items-center gap-2">
        <input v-model="rootPath" class="tw-input flex-1 text-xs font-mono" placeholder="扫描起始目录绝对路径..." />
        <button class="btn-secondary text-xs" @click="pickerOpen = true">
          <FolderOpen class="w-3.5 h-3.5" /> 选择目录
        </button>
      </div>

      <div class="space-y-1.5">
        <div class="text-xs text-[var(--text-secondary)]">筛选关键词（每行一个，自动大小写折叠去重）</div>
        <textarea v-model="termsText" rows="3" class="tw-textarea w-full font-mono text-xs" />
      </div>

      <div class="flex items-center justify-between gap-2">
        <label class="inline-flex items-center gap-1.5 text-xs cursor-pointer">
          <input v-model="onlyMatched" type="checkbox" class="accent-amber-400" /> 仅显示命中文件
        </label>
        <button class="btn-primary text-xs" :disabled="!rootPath || loading" @click="runScan">
          <Search class="w-3.5 h-3.5" /> {{ loading ? '扫描中...' : '开始目录树扫描' }}
        </button>
      </div>
    </div>

    <div v-if="errorMsg" class="p-3 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
      {{ errorMsg }}
    </div>
    <div v-if="infoMsg" class="p-3 rounded-xl bg-emerald-500/10 border border-emerald-500/30 text-xs text-emerald-400">
      {{ infoMsg }}
    </div>

    <div v-if="scanRes" class="glass-card overflow-hidden">
      <div class="flex flex-wrap items-center justify-between gap-2 px-4 py-2.5 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] text-xs">
        <div class="flex items-center gap-2">
          <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">扫描 {{ scanRes.totalFiles }} 个文件</span>
          <span class="px-2 py-0.5 rounded-full bg-amber-500/15 text-amber-400">命中 {{ scanRes.matchedCount }}</span>
          <span v-if="scanRes.issues?.length" class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400 inline-flex items-center gap-1">
            <AlertTriangle class="w-3 h-3" /> 异常项 {{ scanRes.issues.length }}
          </span>
        </div>
        <div class="flex items-center gap-2">
          <button class="btn-secondary !py-1 text-[11px]" @click="toggleSelectAllMatched">全选/取消命中项</button>
          <button
            class="btn-danger !py-1 text-[11px]"
            :disabled="!selectedPaths.length || loading"
            @click="removeSelected"
          >
            <Trash2 class="w-3 h-3" /> 安全删除选中 ({{ selectedPaths.length }})
          </button>
        </div>
      </div>

      <div class="max-h-[420px] overflow-y-auto">
        <table class="w-full text-xs text-left font-mono">
          <thead class="bg-[var(--bg-elevated)] text-[var(--text-muted)]">
            <tr>
              <th class="px-3 py-2 w-10">选</th>
              <th class="px-3 py-2">相对路径</th>
              <th class="px-3 py-2">命中关键词</th>
            </tr>
          </thead>
          <tbody class="divide-y divide-[var(--border-subtle)]">
            <tr v-for="f in visibleFiles" :key="f.absolutePath" class="hover:bg-sky-500/5">
              <td class="px-3 py-1.5">
                <input v-model="selectedPaths" type="checkbox" :value="f.absolutePath" class="accent-amber-400" />
              </td>
              <td class="px-3 py-1.5 break-all">{{ f.relativePath }}</td>
              <td class="px-3 py-1.5">
                <span
                  v-for="h in f.hits"
                  :key="h"
                  class="inline-block mr-1 px-1.5 py-0.5 rounded bg-amber-500/15 text-amber-400 text-[10px]"
                >
                  {{ h }}
                </span>
              </td>
            </tr>
            <tr v-if="!visibleFiles.length">
              <td colspan="3" class="py-8 text-center text-[var(--text-muted)]">无匹配文件</td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>

    <FilePickerModal :open="pickerOpen" mode="dir" @close="pickerOpen = false" @select="rootPath = $event" />
  </div>
</template>
