<script setup lang="ts">
import { computed, ref, watch } from 'vue'
import { Server, Folder, FileText, ArrowUp, X, Check, Loader2, PlugZap, ChevronRight } from 'lucide-vue-next'
import { apiRequest, formatBytes } from '../lib/api'

export interface RemoteConfig {
  host: string
  port: number
  user: string
  password: string
  keyPath: string
  remotePath: string
}

interface RemoteEntry {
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
  initial?: Partial<RemoteConfig>
}>()

const emit = defineEmits<{
  (e: 'close'): void
  (e: 'select', cfg: RemoteConfig): void
}>()

const host = ref(sessionStorage.getItem('tw_ssh_host') || '')
const port = ref(Number(sessionStorage.getItem('tw_ssh_port') || '22'))
const user = ref(sessionStorage.getItem('tw_ssh_user') || '')
const password = ref('')
const keyPath = ref(sessionStorage.getItem('tw_ssh_key') || '')
const currentPath = ref('')
const parentPath = ref('')
const pathInput = ref('')
const entries = ref<RemoteEntry[]>([])
const connected = ref(false)
const loading = ref(false)
const statusMsg = ref('')
const errorMsg = ref('')

watch(
  () => props.open,
  (val) => {
    if (val && props.initial) {
      if (props.initial.host) host.value = props.initial.host
      if (props.initial.port) port.value = props.initial.port
      if (props.initial.user) user.value = props.initial.user
      if (props.initial.password) password.value = props.initial.password
      if (props.initial.keyPath) keyPath.value = props.initial.keyPath
      if (props.initial.remotePath) pathInput.value = props.initial.remotePath
    }
  },
)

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

function saveNonSecretProfile() {
  sessionStorage.setItem('tw_ssh_host', host.value.trim())
  sessionStorage.setItem('tw_ssh_port', String(port.value || 22))
  sessionStorage.setItem('tw_ssh_user', user.value.trim())
  sessionStorage.setItem('tw_ssh_key', keyPath.value.trim())
}

function makePayload(pathOverride?: string): RemoteConfig {
  return {
    host: host.value.trim(),
    port: port.value || 22,
    user: user.value.trim(),
    password: password.value,
    keyPath: keyPath.value.trim(),
    remotePath: pathOverride ?? pathInput.value.trim(),
  }
}

async function testConn() {
  loading.value = true
  errorMsg.value = ''
  statusMsg.value = ''
  try {
    saveNonSecretProfile()
    const res = await apiRequest<{ message: string }>('/api/remote/test', { body: makePayload() })
    statusMsg.value = res.message
  } catch (e: any) {
    errorMsg.value = e.message || 'SSH 连接失败'
  } finally {
    loading.value = false
  }
}

async function browse(targetPath?: string) {
  loading.value = true
  errorMsg.value = ''
  try {
    saveNonSecretProfile()
    const res = await apiRequest<{ path: string; parent: string; entries: RemoteEntry[] }>('/api/remote/list', {
      body: makePayload(targetPath ?? pathInput.value.trim()),
    })
    currentPath.value = res.path
    parentPath.value = res.parent || ''
    pathInput.value = res.path
    entries.value = res.entries || []
    connected.value = true
  } catch (e: any) {
    errorMsg.value = e.message || '读取远程目录失败'
  } finally {
    loading.value = false
  }
}

function handleEntryClick(item: RemoteEntry) {
  if (item.isDir) {
    browse(item.path)
  } else if (props.mode === 'file') {
    emit('select', makePayload(item.path))
    emit('close')
  }
}

function confirmCurrent() {
  const chosen = pathInput.value.trim() || currentPath.value
  if (!host.value.trim() || !chosen) {
    errorMsg.value = '请先填写远程主机与路径'
    return
  }
  saveNonSecretProfile()
  emit('select', makePayload(chosen))
  emit('close')
}
</script>

<template>
  <Teleport to="body">
    <div
      v-if="open"
      class="fixed inset-0 z-50 flex items-center justify-center bg-black/70 backdrop-blur-md p-4"
      @click.self="emit('close')"
    >
      <div class="glass-card w-full max-w-3xl overflow-hidden shadow-2xl flex flex-col max-h-[86vh]">
        <div class="flex items-center justify-between px-5 py-3.5 border-b border-[var(--border-subtle)]">
          <div class="flex items-center gap-2.5 font-semibold text-sm">
            <div class="w-7 h-7 rounded-lg bg-sky-500/15 border border-sky-500/30 flex items-center justify-center text-sky-400">
              <Server class="w-4 h-4" />
            </div>
            <span>{{ mode === 'dir' ? '连接远程服务器并选择目录 (SSH)' : '连接远程服务器并选择文件 (SSH)' }}</span>
          </div>
          <button class="btn-secondary !p-1.5" @click="emit('close')">
            <X class="w-4 h-4" />
          </button>
        </div>

        <!-- SSH Connection Form -->
        <div class="p-4 border-b border-[var(--border-subtle)] bg-[var(--bg-elevated)] space-y-2.5">
          <div class="grid grid-cols-1 sm:grid-cols-12 gap-2.5">
            <input v-model="host" class="tw-input sm:col-span-5 text-xs font-mono" placeholder="主机 IP 或域名（如 192.168.1.10）" />
            <input v-model.number="port" type="number" class="tw-input sm:col-span-2 text-xs font-mono" placeholder="端口 22" />
            <input v-model="user" class="tw-input sm:col-span-5 text-xs font-mono" placeholder="用户名（如 nusp / root）" />
          </div>
          <div class="grid grid-cols-1 sm:grid-cols-12 gap-2.5">
            <input
              v-model="password"
              type="password"
              class="tw-input sm:col-span-5 text-xs font-mono"
              placeholder="SSH 密码（仅内存使用，免密登录可留空）"
            />
            <input
              v-model="keyPath"
              class="tw-input sm:col-span-4 text-xs font-mono"
              placeholder="私钥路径（可选，如 ~/.ssh/id_rsa）"
            />
            <div class="sm:col-span-3 flex items-center gap-1.5">
              <button class="btn-secondary flex-1 justify-center text-xs !py-1.5" :disabled="!host || loading" @click="testConn">
                <PlugZap class="w-3.5 h-3.5 text-amber-400" /> 测试
              </button>
              <button class="btn-primary flex-1 justify-center text-xs !py-1.5" :disabled="!host || loading" @click="browse()">
                浏览
              </button>
            </div>
          </div>

          <div v-if="statusMsg" class="text-xs text-emerald-400">{{ statusMsg }}</div>
          <div v-if="errorMsg" class="text-xs text-rose-400">{{ errorMsg }}</div>
        </div>

        <!-- Remote Path & Breadcrumbs -->
        <div class="px-4 py-2.5 border-b border-[var(--border-subtle)] space-y-1.5">
          <div v-if="connected" class="flex items-center gap-1 overflow-x-auto text-[11px] font-mono">
            <template v-for="(b, idx) in breadcrumbs" :key="b.path">
              <ChevronRight v-if="idx > 0" class="w-3 h-3 text-[var(--text-muted)] shrink-0" />
              <button
                class="px-1.5 py-0.5 rounded hover:bg-sky-500/15 text-[var(--text-secondary)] hover:text-sky-400 cursor-pointer shrink-0"
                @click="browse(b.path)"
              >
                {{ b.label }}
              </button>
            </template>
          </div>
          <div class="flex items-center gap-2">
            <button
              class="btn-secondary !px-2.5 !py-1.5"
              :disabled="!parentPath || loading"
              title="上一级目录"
              @click="browse(parentPath)"
            >
              <ArrowUp class="w-3.5 h-3.5" />
            </button>
            <input
              v-model="pathInput"
              class="tw-input flex-1 text-xs font-mono"
              placeholder="远程绝对路径（留空点击“浏览”默认打开远程用户主目录）..."
              @keyup.enter="browse(pathInput)"
            />
          </div>
        </div>

        <!-- Remote File Listing -->
        <div class="flex-1 overflow-y-auto divide-y divide-[var(--border-subtle)] min-h-[240px]">
          <div v-if="loading" class="flex items-center justify-center py-12 gap-2 text-xs text-[var(--text-secondary)]">
            <Loader2 class="w-4 h-4 animate-spin text-sky-400" /> 正在通过 SSH 读取远程目录...
          </div>
          <div v-else-if="!connected" class="py-12 text-center text-xs text-[var(--text-muted)]">
            填写远程主机信息后点击「浏览」即可像本地目录一样浏览远程服务器，或直接输入完整远程路径后点右下角确认
          </div>
          <div v-else-if="!entries.length" class="py-12 text-center text-xs text-[var(--text-muted)]">
            远程目录为空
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
              <span v-if="item.isSymlink" class="text-[10px] px-1.5 py-0.5 rounded bg-violet-500/15 text-violet-300">
                symlink
              </span>
            </div>
            <div class="flex items-center gap-4 text-[11px] text-[var(--text-muted)] font-mono shrink-0 ml-3">
              <span>{{ item.isDir ? '目录' : formatBytes(item.size) }}</span>
              <span class="hidden sm:inline">{{ item.mtime }}</span>
            </div>
          </button>
        </div>

        <div class="flex items-center justify-between px-4 py-3 border-t border-[var(--border-subtle)] bg-[var(--bg-elevated)]">
          <span class="text-[11px] text-[var(--text-muted)] font-mono truncate max-w-[65%]">
            {{ host ? `ssh://${user ? user + '@' : ''}${host}:${port}${pathInput || currentPath}` : '未连接' }}
          </span>
          <div class="flex items-center gap-2">
            <button class="btn-secondary text-xs" @click="emit('close')">取消</button>
            <button class="btn-primary text-xs" :disabled="!host || !(pathInput || currentPath)" @click="confirmCurrent">
              <Check class="w-3.5 h-3.5" /> {{ mode === 'dir' ? '选择此远程目录' : '加载此远程文件' }}
            </button>
          </div>
        </div>
      </div>
    </div>
  </Teleport>
</template>
