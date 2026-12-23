<script setup lang="ts">
import { ref } from 'vue'
import { ChevronRight, ChevronDown } from 'lucide-vue-next'

export interface AstNode {
  kind: string
  label: string
  value: string
  line: number
  column: number
  children?: AstNode[]
}

const props = defineProps<{
  node: AstNode
  depth?: number
}>()

const expanded = ref((props.depth ?? 0) < 2)
</script>

<template>
  <div>
    <div
      class="flex items-center gap-1.5 py-1 px-2 rounded-md hover:bg-sky-500/10 cursor-pointer text-xs font-mono"
      :style="{ paddingLeft: `${(depth ?? 0) * 14 + 8}px` }"
      @click="node.children?.length && (expanded = !expanded)"
    >
      <span class="w-3.5 h-3.5 flex items-center justify-center text-[var(--text-muted)] shrink-0">
        <ChevronDown v-if="node.children?.length && expanded" class="w-3.5 h-3.5" />
        <ChevronRight v-else-if="node.children?.length" class="w-3.5 h-3.5" />
      </span>
      <span class="text-sky-400 font-medium">{{ node.label || node.kind }}</span>
      <span v-if="node.value" class="text-[var(--text-secondary)] truncate">= {{ node.value }}</span>
      <span class="ml-auto text-[10px] px-1.5 py-0.5 rounded bg-[var(--bg-elevated)] text-[var(--text-muted)] shrink-0">
        {{ node.kind }}<template v-if="node.line > 0"> :L{{ node.line }}</template>
      </span>
    </div>
    <div v-if="expanded && node.children?.length">
      <TreeNodeItem
        v-for="(child, idx) in node.children"
        :key="idx"
        :node="child"
        :depth="(depth ?? 0) + 1"
      />
    </div>
  </div>
</template>
