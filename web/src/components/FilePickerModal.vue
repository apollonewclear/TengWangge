<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import { Folder, FileText, ArrowUp, X, Check, Loader2, ChevronRight } from 'lucide-vue-next'
import { apiRequest, formatBytes } from '../lib/api'

interface FsEntry {
  name: string
  path: string
  isDir: boolean
  isSymlink: boolean
  size: number
  mtime: string
}

const props = defineProps<{
  open: boolean
  mode: 'file' | 'dir'
  title?: string
  initialPath?: string
}>()

const emit = defineEmits<{
  (e: 'close'): void
  (e: 'select', path: string): void
}>()

const currentPath = ref('')
const parentPath = ref('')
const pathInput = ref('')
const entries = ref<FsEntry[]>([])
const loading = ref(false)
const errorMsg = ref('')

const breadcrumbs = computed(() => {
  const parts = currentPath.value.split('/').filter(Boolean)
  const res: Array<{ label: string; path: string }> = [{ label: '/', path: '/' }]
  let acc = ''
  for (const p of parts) {
    acc += '/' + p
    res.push({ label: p, path: acc })
  }
  return res
})

async function loadDir(target?: string) {
  loading.value = true
  errorMsg.value = ''
  try {
    const q = target ? `?path=${encodeURIComponent(target)}` : ''
    const res = await apiRequest<{ path: string; parent: string; entries: FsEntry[] }>(`/api/fs/list${q}`)
    currentPath.value = res.path
    parentPath.value = res.parent || ''
    pathInput.value = res.path
    entries.value = res.entries
  } catch (e: any) {
    errorMsg.value = e.message || '无法读取目录'
  } finally {
    loading.value = false
  }
}

watch(
  () => props.open,
  (val) => {
    if (val) loadDir(props.initialPath || currentPath.value || undefined)
  },
)

function handleEntryClick(entry: FsEntry) {
  if (entry.isDir) loadDir(entry.path)
  else if (props.mode === 'file') {
    emit('select', entry.path)
    emit('close')
  }
}

function selectCurrentDir() {
  if (currentPath.value) {
    emit('select', currentPath.value)
    emit('close')
  }
}
</script>

<template>
  <Teleport to="body">
    <div
      v-if="open"
      class="fixed inset-0 z-50 flex items-center justify-center bg-black/65 backdrop-blur-md p-4"
      @click.self="emit('close')"
    >
      <div class="glass-card w-full max-w-2xl overflow-hidden shadow-2xl flex flex-col max-h-[82vh]">
        <div class="flex items-center justify-between px-4 py-3 border-b border-[var(--border-subtle)]">
          <div class="flex items-center gap-2 font-semibold text-sm">
            <Folder class="w-4 h-4 text-sky-400" />
            <span>{{ title || (mode === 'dir' ? '选择宿主机目录' : '选择宿主机文件') }}</span>
          </div>
          <button class="btn-secondary !p-1.5" @click="emit('close')">
            <X class="w-4 h-4" />
          </button>
        </div>

        <!-- Breadcrumb + Direct Path Input -->
        <div class="px-4 py-2.5 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] space-y-2">
          <div class="flex items-center gap-1 overflow-x-auto text-[11px] font-mono">
            <template v-for="(b, idx) in breadcrumbs" :key="b.path">
              <ChevronRight v-if="idx > 0" class="w-3 h-3 text-[var(--text-muted)] shrink-0" />
              <button
                class="px-1.5 py-0.5 rounded hover:bg-sky-500/15 text-[var(--text-secondary)] hover:text-sky-400 cursor-pointer shrink-0"
                @click="loadDir(b.path)"
              >
                {{ b.label }}
              </button>
            </template>
          </div>
          <div class="flex items-center gap-2">
            <button
              class="btn-secondary !px-2.5 !py-1.5"
              :disabled="!parentPath || loading"
              title="返回上一级"
              @click="loadDir(parentPath)"
            >
              <ArrowUp class="w-3.5 h-3.5" />
            </button>
            <input
              v-model="pathInput"
              class="tw-input flex-1 text-xs font-mono"
              placeholder="输入绝对路径回车跳转..."
              @keyup.enter="loadDir(pathInput)"
            />
            <button class="btn-secondary text-xs" @click="loadDir(pathInput)">跳转</button>
          </div>
        </div>

        <div v-if="errorMsg" class="px-4 py-2 text-xs text-rose-400 bg-rose-500/10 border-b border-rose-500/20">
          {{ errorMsg }}
        </div>

        <div class="flex-1 overflow-y-auto divide-y divide-[var(--border-subtle)] min-h-[280px]">
          <div v-if="loading" class="flex items-center justify-center py-12 text-[var(--text-secondary)] gap-2">
            <Loader2 class="w-4 h-4 animate-spin text-sky-400" />
            <span>正在读取目录...</span>
          </div>
          <div v-else-if="!entries.length" class="py-12 text-center text-xs text-[var(--text-muted)]">
            当前目录为空
          </div>
          <button
            v-for="item in entries"
            v-else
            :key="item.path"
            class="w-full flex items-center justify-between px-4 py-2 text-left hover:bg-sky-500/10 transition-colors cursor-pointer"
            @click="handleEntryClick(item)"
          >
            <div class="flex items-center gap-2.5 min-w-0">
              <Folder v-if="item.isDir" class="w-4 h-4 text-amber-400 shrink-0" />
              <FileText v-else class="w-4 h-4 text-sky-400 shrink-0" />
              <span class="truncate text-xs font-medium">{{ item.name }}</span>
              <span
                v-if="item.isSymlink"
                class="text-[10px] px-1.5 py-0.5 rounded bg-violet-500/15 text-violet-300"
              >
                symlink
              </span>
            </div>
            <div class="flex items-center gap-4 text-[11px] text-[var(--text-muted)] shrink-0 ml-3 font-mono">
              <span>{{ item.isDir ? '目录' : formatBytes(item.size) }}</span>
              <span class="hidden sm:inline">{{ item.mtime }}</span>
            </div>
          </button>
        </div>

        <div class="flex items-center justify-between px-4 py-3 border-t border-[var(--border-subtle)] bg-[var(--bg-elevated)]">
          <span class="text-[11px] text-[var(--text-muted)] font-mono truncate max-w-[65%]">
            {{ currentPath }}
          </span>
          <div class="flex items-center gap-2">
            <button class="btn-secondary text-xs" @click="emit('close')">取消</button>
            <button v-if="mode === 'dir'" class="btn-primary text-xs" @click="selectCurrentDir">
              <Check class="w-3.5 h-3.5" /> 选择此目录
            </button>
          </div>
        </div>
      </div>
    </div>
  </Teleport>
</template>
