<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { Rocket, ShieldCheck, Play, CheckCircle2, Sparkles, RefreshCw, ArrowRight, Terminal } from 'lucide-vue-next'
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
    if (plans.value.length && !selectedPlanId.value) selectedPlanId.value = plans.value[0].id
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
    preflightRes.value = await apiRequest('/api/deploy/preflight', { body: { planId: selectedPlanId.value } })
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
    execRes.value = await apiRequest('/api/deploy/execute', { body: { planId: selectedPlanId.value } })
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
    verifyRes.value = await apiRequest('/api/deploy/verify', { body: { planId: selectedPlanId.value } })
  } catch (e: any) {
    errorMsg.value = e.message
  } finally {
    loading.value = false
  }
}

onMounted(loadPlans)
</script>

<template>
  <div class="space-y-5">
    <!-- Action Header -->
    <div class="glass-card p-4 flex flex-wrap items-center justify-between gap-3">
      <div class="flex flex-wrap items-center gap-2.5">
        <div class="w-9 h-9 rounded-xl bg-violet-500/15 border border-violet-500/30 flex items-center justify-center text-violet-400">
          <Rocket class="w-4 h-4" />
        </div>
        <select v-model="selectedPlanId" class="tw-select text-xs min-w-[240px] font-medium">
          <option v-if="!plans.length" value="">暂无方案（点击右侧生成演示方案）</option>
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
          <ShieldCheck class="w-3.5 h-3.5 text-sky-400" /> 预检
        </button>
        <button class="btn-primary text-xs" :disabled="!selectedPlanId || loading" @click="runExecute">
          <Play class="w-3.5 h-3.5" /> 执行部署
        </button>
        <button class="btn-secondary text-xs" :disabled="!selectedPlanId || loading" @click="runVerify">
          <CheckCircle2 class="w-3.5 h-3.5 text-emerald-400" /> 全量校验
        </button>
      </div>
    </div>

    <div v-if="errorMsg" class="p-3.5 rounded-xl bg-rose-500/10 border border-rose-500/30 text-xs text-rose-400">
      {{ errorMsg }}
    </div>

    <!-- Visual Connected Pipeline Canvas -->
    <div v-if="activePlan()" class="glass-card p-5 space-y-4">
      <div class="flex items-center justify-between">
        <div>
          <h3 class="font-semibold text-sm">{{ activePlan().name }}</h3>
          <p class="text-xs text-[var(--text-secondary)] mt-0.5">
            与 Qt 桌面版 100% 共用 <code class="text-sky-400">tools/deploy/deploy/plans.json</code>（0600 权限）
          </p>
        </div>
        <span class="text-xs px-3 py-1 rounded-full bg-violet-500/15 text-violet-300 border border-violet-500/30 font-mono">
          {{ activePlan().stepCount }} Stages
        </span>
      </div>

      <div class="flex flex-wrap items-stretch gap-3">
        <template v-for="(s, idx) in activePlan().steps" :key="s.id">
          <div class="flex-1 min-w-[220px] max-w-[300px] p-4 rounded-2xl bg-[var(--bg-input)] border border-[var(--border-subtle)] hover:border-violet-400/45 transition-all space-y-2">
            <div class="flex items-center justify-between gap-2">
              <span class="w-6 h-6 rounded-lg bg-gradient-to-br from-sky-500 to-violet-600 text-white text-[11px] font-mono font-bold flex items-center justify-center">
                {{ s.hierarchyNo }}
              </span>
              <span class="text-[10px] px-2 py-0.5 rounded-full bg-violet-500/15 text-violet-300 font-medium">
                {{ s.type }}
              </span>
            </div>
            <div class="font-semibold text-xs">{{ s.name }}</div>
            <div v-if="s.groupPath" class="text-[11px] text-[var(--text-muted)]">{{ s.groupPath }}</div>
            <div v-if="s.targetPath" class="text-[11px] font-mono text-sky-400/90 truncate" :title="s.targetPath">
              → {{ s.targetPath }}
            </div>
          </div>
          <div
            v-if="idx < activePlan().steps.length - 1"
            class="hidden md:flex items-center text-[var(--text-muted)]"
          >
            <ArrowRight class="w-4 h-4 opacity-50" />
          </div>
        </template>
      </div>
    </div>

    <!-- Preflight -->
    <div v-if="preflightRes" class="glass-card p-4 space-y-2">
      <span
        class="inline-block text-xs px-2.5 py-1 rounded-full font-medium"
        :class="preflightRes.passed ? 'bg-emerald-500/15 text-emerald-400' : 'bg-amber-500/15 text-amber-400'"
      >
        {{ preflightRes.passed ? '✓ 预检全部通过' : `发现 ${preflightRes.warnings.length} 条预检提示` }}
      </span>
      <ul v-if="preflightRes.warnings?.length" class="text-xs text-amber-300 space-y-1 list-disc pl-5">
        <li v-for="(w, i) in preflightRes.warnings" :key="i">{{ w }}</li>
      </ul>
    </div>

    <!-- Execution Console -->
    <div v-if="execRes" class="code-window">
      <div class="code-window-bar text-xs">
        <div class="flex items-center gap-2 font-semibold">
          <Terminal class="w-3.5 h-3.5 text-sky-400" /> 部署执行实时回执
        </div>
        <span
          class="px-2 py-0.5 rounded-full text-[11px]"
          :class="execRes.ok ? 'bg-emerald-500/15 text-emerald-400' : 'bg-rose-500/15 text-rose-400'"
        >
          {{ execRes.ok ? '全部步骤成功' : '存在失败步骤' }}
        </span>
      </div>
      <div class="p-4 space-y-2.5">
        <div
          v-for="(r, idx) in execRes.records"
          :key="idx"
          class="p-3 rounded-xl bg-[var(--bg-input)] border border-[var(--border-subtle)] text-xs space-y-1"
        >
          <div class="flex items-center justify-between font-mono">
            <span class="font-semibold">#{{ r.hierarchyNo }} {{ r.stepName }}</span>
            <span class="text-[11px] text-[var(--text-muted)]">{{ r.state }} · {{ r.elapsedMs }} ms</span>
          </div>
          <div v-if="r.summary" class="text-[var(--text-secondary)]">{{ r.summary }}</div>
          <div v-if="r.error" class="text-rose-400">{{ r.error }}</div>
        </div>
      </div>
    </div>

    <!-- Full Verify -->
    <div v-if="verifyRes" class="code-window">
      <div class="code-window-bar text-xs">
        <span class="font-semibold">全量校验报告</span>
        <div class="flex items-center gap-2">
          <span class="px-2 py-0.5 rounded-full bg-emerald-500/15 text-emerald-400">通过 {{ verifyRes.passCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-sky-500/15 text-sky-400">覆盖 {{ verifyRes.overriddenCount }}</span>
          <span class="px-2 py-0.5 rounded-full bg-rose-500/15 text-rose-400">
            异常 {{ verifyRes.mismatchCount + verifyRes.missingCount + verifyRes.errorCount }}
          </span>
        </div>
      </div>
      <pre class="p-4 font-mono text-xs overflow-x-auto max-h-[260px]">{{ verifyRes.report }}</pre>
    </div>
  </div>
</template>
