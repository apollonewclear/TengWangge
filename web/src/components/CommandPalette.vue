<script setup lang="ts">
import { computed, nextTick, ref, watch } from 'vue'
import { Search, Columns2, Sun, Moon, ArrowRight } from 'lucide-vue-next'
import { TOOLS, type ToolId } from '../lib/tools'

const props = defineProps<{
  open: boolean
  isDark: boolean
}>()

const emit = defineEmits<{
  (e: 'close'): void
  (e: 'selectTool', id: ToolId): void
  (e: 'openInSplit', id: ToolId): void
  (e: 'toggleTheme'): void
}>()

const query = ref('')
const activeIdx = ref(0)
const inputRef = ref<HTMLInputElement | null>(null)

const filteredTools = computed(() => {
  const q = query.value.trim().toLowerCase()
  if (!q) return TOOLS
  return TOOLS.filter(
    (t) =>
      t.title.toLowerCase().includes(q) ||
      t.subtitle.toLowerCase().includes(q) ||
      t.id.toLowerCase().includes(q) ||
      t.category.toLowerCase().includes(q),
  )
})

watch(
  () => props.open,
  async (val) => {
    if (val) {
      query.value = ''
      activeIdx.value = 0
      await nextTick()
      inputRef.value?.focus()
    }
  },
)

watch(query, () => {
  activeIdx.value = 0
})

function onKey(e: KeyboardEvent) {
  const len = filteredTools.value.length
  if (e.key === 'Escape') {
    emit('close')
  } else if (e.key === 'ArrowDown' && len > 0) {
    e.preventDefault()
    activeIdx.value = (activeIdx.value + 1) % len
  } else if (e.key === 'ArrowUp' && len > 0) {
    e.preventDefault()
    activeIdx.value = (activeIdx.value - 1 + len) % len
  } else if (e.key === 'Enter' && len > 0) {
    e.preventDefault()
    emit('selectTool', filteredTools.value[activeIdx.value].id)
    emit('close')
  }
}
</script>

<template>
  <Teleport to="body">
    <div
      v-if="open"
      class="fixed inset-0 z-50 flex items-start justify-center pt-[11vh] bg-black/65 backdrop-blur-md p-4"
      @click.self="emit('close')"
    >
      <div class="glass-card w-full max-w-xl overflow-hidden shadow-2xl !border-sky-400/35">
        <div class="flex items-center gap-3 px-4 py-3.5 border-b border-[var(--border-subtle)]">
          <Search class="w-4 h-4 text-sky-400 shrink-0" />
          <input
            ref="inputRef"
            v-model="query"
            class="flex-1 bg-transparent outline-none text-sm text-[var(--text-primary)] placeholder:text-[var(--text-muted)]"
            placeholder="快速跳转任意运维模块（↑↓ 选择，Enter 确认）..."
            @keydown="onKey"
          />
          <kbd class="text-[10px] font-mono px-1.5 py-0.5 rounded-md bg-[var(--bg-elevated)] text-[var(--text-muted)] border border-[var(--border-subtle)]">
            ESC
          </kbd>
        </div>

        <div class="max-h-[380px] overflow-y-auto p-2 space-y-1">
          <div class="px-2.5 py-1 text-[10px] uppercase tracking-wider font-semibold text-[var(--text-muted)]">
            运维模块
          </div>
          <div
            v-for="(tool, i) in filteredTools"
            :key="tool.id"
            class="group flex items-center justify-between px-3 py-2.5 rounded-xl cursor-pointer transition-all"
            :class="
              i === activeIdx
                ? 'bg-gradient-to-r from-sky-500/18 via-indigo-500/12 to-transparent ring-1 ring-sky-400/30'
                : 'hover:bg-white/5'
            "
            @mouseenter="activeIdx = i"
            @click="emit('selectTool', tool.id); emit('close')"
          >
            <div class="min-w-0">
              <div class="flex items-center gap-2">
                <span class="w-2 h-2 rounded-full" :style="{ backgroundColor: tool.accent }" />
                <span class="font-semibold text-sm">{{ tool.title }}</span>
                <span class="text-[10px] px-1.5 py-0.5 rounded-md bg-[var(--bg-elevated)] text-[var(--text-muted)]">
                  {{ tool.category }}
                </span>
              </div>
              <div class="text-xs text-[var(--text-secondary)] truncate mt-0.5 pl-4">
                {{ tool.subtitle }}
              </div>
            </div>
            <div class="flex items-center gap-1.5 shrink-0 ml-2">
              <button
                class="opacity-0 group-hover:opacity-100 btn-secondary !px-2 !py-1 text-[11px]"
                title="在右侧分屏打开"
                @click.stop="emit('openInSplit', tool.id); emit('close')"
              >
                <Columns2 class="w-3 h-3" /> 分屏
              </button>
              <ArrowRight class="w-3.5 h-3.5 text-[var(--text-muted)]" />
            </div>
          </div>

          <div class="px-2.5 pt-2 pb-1 text-[10px] uppercase tracking-wider font-semibold text-[var(--text-muted)]">
            外观与视图
          </div>
          <button
            class="w-full flex items-center justify-between px-3 py-2 rounded-xl hover:bg-white/5 text-left cursor-pointer"
            @click="emit('toggleTheme'); emit('close')"
          >
            <div class="flex items-center gap-2.5 text-xs font-medium">
              <Sun v-if="isDark" class="w-4 h-4 text-amber-400" />
              <Moon v-else class="w-4 h-4 text-indigo-400" />
              <span>切换为 {{ isDark ? 'Frosted Daylight 极昼浅色' : 'Obsidian Aurora 深空暗色' }}</span>
            </div>
            <kbd class="text-[10px] font-mono text-[var(--text-muted)]">Ctrl+Shift+T</kbd>
          </button>
        </div>
      </div>
    </div>
  </Teleport>
</template>
