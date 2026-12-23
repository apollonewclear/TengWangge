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
const inputRef = ref<HTMLInputElement | null>(null)

watch(
  () => props.open,
  async (val) => {
    if (val) {
      query.value = ''
      await nextTick()
      inputRef.value?.focus()
    }
  },
)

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
</script>

<template>
  <Teleport to="body">
    <div
      v-if="open"
      class="fixed inset-0 z-50 flex items-start justify-center pt-[12vh] bg-black/60 backdrop-blur-sm p-4"
      @click.self="emit('close')"
    >
      <div class="glass-card w-full max-w-xl overflow-hidden shadow-2xl border-sky-500/30">
        <div class="flex items-center gap-3 px-4 py-3.5 border-b border-[var(--border-subtle)]">
          <Search class="w-4 h-4 text-sky-400 shrink-0" />
          <input
            ref="inputRef"
            v-model="query"
            class="flex-1 bg-transparent outline-none text-sm text-[var(--text-primary)] placeholder:text-[var(--text-muted)]"
            placeholder="输入模块名称、关键字或命令（如 compare / 部署 / 崩溃）..."
            @keydown.esc="emit('close')"
            @keydown.enter="
              filteredTools[0] && (emit('selectTool', filteredTools[0].id), emit('close'))
            "
          />
          <kbd class="text-[11px] px-1.5 py-0.5 rounded bg-[var(--bg-elevated)] text-[var(--text-muted)] border border-[var(--border-subtle)]">
            ESC
          </kbd>
        </div>

        <div class="max-h-[360px] overflow-y-auto p-2 space-y-1">
          <div class="px-2.5 py-1 text-[11px] font-medium text-[var(--text-muted)]">核心模块</div>
          <div
            v-for="tool in filteredTools"
            :key="tool.id"
            class="group flex items-center justify-between px-3 py-2.5 rounded-lg hover:bg-sky-500/10 cursor-pointer transition-colors"
            @click="emit('selectTool', tool.id); emit('close')"
          >
            <div class="min-w-0">
              <div class="flex items-center gap-2">
                <span class="w-2 h-2 rounded-full" :style="{ backgroundColor: tool.accent }" />
                <span class="font-medium text-sm">{{ tool.title }}</span>
                <span class="text-[11px] px-1.5 py-0.5 rounded bg-[var(--bg-elevated)] text-[var(--text-muted)]">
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

          <div class="px-2.5 pt-2 pb-1 text-[11px] font-medium text-[var(--text-muted)]">全局动作</div>
          <button
            class="w-full flex items-center justify-between px-3 py-2 rounded-lg hover:bg-sky-500/10 text-left cursor-pointer"
            @click="emit('toggleTheme'); emit('close')"
          >
            <div class="flex items-center gap-2.5 text-sm">
              <Sun v-if="isDark" class="w-4 h-4 text-amber-400" />
              <Moon v-else class="w-4 h-4 text-indigo-400" />
              <span>切换为 {{ isDark ? 'Frosted Daylight 极昼浅色' : 'Obsidian Aurora 深空暗色' }}</span>
            </div>
            <kbd class="text-[11px] text-[var(--text-muted)]">Ctrl+Shift+T</kbd>
          </button>
        </div>
      </div>
    </div>
  </Teleport>
</template>
