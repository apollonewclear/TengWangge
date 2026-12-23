<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { Rocket, ShieldCheck, Play, CheckCircle2, Sparkles, RefreshCw } from 'lucide-vue-next'
import { apiRequest } from '../lib/api'

const plans = ref<any[]>([])
const selectedPlanId = ref('')
const preflightRes = ref<any>(null)
const execRes = ref<any>(null)
const verifyRes = ref<any>(null)
const loading = ref(false)
const errorMsg = ref('')

const activePlan = () => plans.value.find((p) => p.id === selectedPlanId.value) || null

async function loadPlans() {
  loading.value = true
  errorMsg.value = ''
  try {
    const res = await apiRequest<{ plans: any[] }>('/api/deploy/plans')
    plans.value = res.plans || []
    if (plans.value.length && !selectedPlanId.value) {
      selectedPlanId.value = plans.value[0].id
    }
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function createSample() {
  loading.value = true
  errorMsg.value = ''
  try {
    const res = await apiRequest<{ plan: any }>('/api/deploy/sample', { method: 'POST', body: {} })
    await loadPlans()
    if (res.plan?.id) selectedPlanId.value = res.plan.id
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function runPreflight() {
  if (!selectedPlanId.value) return
  loading.value = true
  errorMsg.value = ''
  try {
    preflightRes.value = await apiRequest('/api/deploy/preflight', {
      body: { planId: selectedPlanId.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function runExecute() {
  if (!selectedPlanId.value) return
  loading.value = true
  errorMsg.value = ''
  try {
    execRes.value = await apiRequest('/api/deploy/execute', {
      body: { planId: selectedPlanId.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

async function runVerify() {
  if (!selectedPlanId.value) return
  loading.value = true
  errorMsg.value = ''
  try {
    verifyRes.value = await apiRequest('/api/deploy/verify', {
      body: { planId: selectedPlanId.value },
    })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

onMounted(loadPlans)
</script>

<template>
  <div class="space-y-4">
    <div class="flex flex-wrap items-center justify-between gap-3">
      <div class="flex items-center gap-2.5">
        <select v-model="selectedPlanId" class="tw-select text-xs min-w-[240px]">
          <option v-if="!plans.length" value="">暂无已保存部署方案</option>
          <option v-for="p in plans" :key="p.id" :value="p.id">
            {{ p.name }}（{{ p.stepCount }} 步）
          </option>
        </select>
        <button class="btn-secondary text-xs" :disabled="loading" @click="loadPlans">
          <RefreshCw class="w-3.5 h-3.5" /> 刷新
        </button>
        <button class="btn-secondary text-xs" :disabled="loading" @click="createSample">
          <Sparkles class="w-3.5 h-3.5 text-violet-400" /> 生成演示方案
        </button>
      </div>

      <div class="flex items-center gap-2">
        <button class="btn-secondary text-xs" :disabled="!selectedPlanId || loading" @click="runPreflight">
          <ShieldCheck class="w-3.5 h-3.5 text-sky-400" /> 预检方案
        </button>
        <button class="btn-primary text-xs" :disabled="!selectedPlanId || loading" @click="runExecute">
          <Play class="w-3.5 h-3.5" /> 执行部署
        </button>
        <button class="btn-secondary text-xs" :disabled="!selectedPlanId || loading" @click="runVerify">
          <CheckCircle2 class="w-3.5 h-3.5 text-emerald-400" /> 全量校验
        </button>
      </div>
    </div>

    <div v-if="errorMsg" class="p-3 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
      {{ errorMsg }}
    </div>

    <!-- Visual Step Flow Cards -->
    <div v-if="activePlan()" class="glass-card p-4 space-y-3">
      <div class="flex items-center justify-between">
        <div>
          <div class="font-semibold text-sm flex items-center gap-2">
            <Rocket class="w-4 h-4 text-violet-400" />
            {{ activePlan().name }}
          </div>
          <div class="text-xs text-[var(--text-secondary)] mt-0.5">
            {{ activePlan().description || '与桌面版共用 plans.json（0600 隔离存储），直接由真实 C++17 部署引擎驱动' }}
          </div>
        </div>
        <span class="text-xs px-2.5 py-1 rounded-full bg-violet-500/15 text-violet-300 font-mono">
          {{ activePlan().stepCount }} Steps
        </span>
      </div>

      <div class="grid grid-cols-1 md:grid-cols-2 xl:grid-cols-3 gap-3">
        <div
          v-for="s in activePlan().steps"
          :key="s.id"
          class="p-3.5 rounded-xl bg-[var(--bg-elevated)] border border-[var(--border-subtle)] space-y-1.5"
        >
          <div class="flex items-center justify-between gap-2">
            <span class="text-[11px] font-mono px-1.5 py-0.5 rounded bg-sky-500/15 text-sky-400">
              #{{ s.hierarchyNo }}
            </span>
            <span class="text-[11px] px-2 py-0.5 rounded-full bg-violet-500/15 text-violet-300">
              {{ s.type }}
            </span>
          </div>
          <div class="font-medium text-xs">{{ s.name }}</div>
          <div v-if="s.groupPath" class="text-[11px] text-[var(--text-muted)]">分组：{{ s.groupPath }}</div>
          <div v-if="s.targetPath" class="text-[11px] font-mono text-[var(--text-secondary)] truncate" :title="s.targetPath">
            → {{ s.targetPath }}
          </div>
        </div>
      </div>
    </div>

    <!-- Preflight -->
    <div v-if="preflightRes" class="glass-card p-4 space-y-2">
      <div class="text-xs font-semibold flex items-center gap-2">
        <span
          class="px-2 py-0.5 rounded-full"
          :class="preflightRes.passed ? 'bg-emerald-500/15 text-emerald-400' : 'bg-amber-500/15 text-amber-400'"
        >
          {{ preflightRes.passed ? '预检全部通过' : `发现 ${preflightRes.warnings.length} 条预检提示` }}
        </span>
      </div>
      <ul v-if="preflightRes.warnings?.length" class="text-xs text-amber-300 space-y-1 list-disc pl-5">
        <li v-for="(w, i) in preflightRes.warnings" :key="i">{{ w }}</li>
      </ul>
    </div>

    <!-- Execution Records -->
    <div v-if="execRes" class="glass-card p-4 space-y-3">
      <div class="flex items-center justify-between text-xs">
        <span class="font-semibold">执行结果</span>
        <span
          class="px-2 py-0.5 rounded-full"
          :class="execRes.ok ? 'bg-emerald-500/15 text-emerald-400' : 'bg-rose-500/15 text-rose-400'"
        >
          {{ execRes.ok ? '全部步骤成功' : '存在失败步骤' }}
        </span>
      </div>
      <div class="space-y-2">
        <div
          v-for="(r, idx) in execRes.records"
          :key="idx"
          class="p-3 rounded-xl bg-[var(--bg-canvas)] border border-[var(--border-subtle)] text-xs space-y-1"
        >
          <div class="flex items-center justify-between">
            <span class="font-medium font-mono">#{{ r.hierarchyNo }} {{ r.stepName }}</span>
            <span class="text-[11px] text-[var(--text-muted)] font-mono">{{ r.state }} · {{ r.elapsedMs }} ms</span>
          </div>
          <div v-if="r.summary" class="text-[var(--text-secondary)]">{{ r.summary }}</div>
          <div v-if="r.error" class="text-rose-400">{{ r.error }}</div>
        </div>
      </div>
    </div>

    <!-- Full Verify -->
    <div v-if="verifyRes" class="glass-card p-4 space-y-3">
      <div class="flex flex-wrap items-center gap-2 text-xs">
        <span class="font-semibold">全量校验结果：</span>
        <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">通过 {{ verifyRes.passCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">覆盖跳过 {{ verifyRes.overriddenCount }}</span>
        <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">
          异常 {{ verifyRes.mismatchCount + verifyRes.missingCount + verifyRes.errorCount }}
        </span>
      </div>
      <pre class="p-3 rounded-lg bg-[var(--bg-canvas)] border border-[var(--border-subtle)] font-mono text-xs overflow-x-auto max-h-[260px]">{{ verifyRes.report }}</pre>
    </div>
  </div>
</template>
