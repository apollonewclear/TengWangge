export interface SysInfoSnapshot {
  ok: boolean
  timestamp: string
  cpuPercent: number
  memPercent: number
  memUsedBytes: number
  memTotalBytes: number
  diskPercent: number
  diskUsedBytes: number
  diskTotalBytes: number
  uptimeSeconds: number
  loadAvg: string
  hostName: string
  osName: string
  kernelType: string
  kernelVersion: string
  cpuArch: string
  qtVersion: string
  appVersion: string
  user: string
  dataDir: string
  nics: Array<{ name: string; state: string; mac: string }>
}

let sessionToken = ''

export function initAuthFromUrl(): string {
  const params = new URLSearchParams(window.location.search)
  const tok = params.get('token')
  if (tok) {
    sessionToken = tok
    sessionStorage.setItem('tw_token', tok)
    // Strip token from browser address bar for cleanliness
    const cleanUrl = window.location.pathname + window.location.hash
    window.history.replaceState({}, '', cleanUrl)
  } else {
    sessionToken = sessionStorage.getItem('tw_token') || ''
  }
  return sessionToken
}

export function getSessionToken(): string {
  return sessionToken
}

export function setSessionToken(tok: string): void {
  sessionToken = tok.trim()
  if (sessionToken) sessionStorage.setItem('tw_token', sessionToken)
  else sessionStorage.removeItem('tw_token')
}

export async function apiRequest<T = any>(
  path: string,
  options: { method?: string; body?: unknown } = {},
): Promise<T> {
  const headers: Record<string, string> = {}
  if (options.body !== undefined) {
    headers['Content-Type'] = 'application/json'
  }
  if (sessionToken) {
    headers['X-TW-Token'] = sessionToken
  }

  const res = await fetch(path, {
    method: options.method || (options.body !== undefined ? 'POST' : 'GET'),
    headers,
    credentials: 'same-origin',
    body: options.body !== undefined ? JSON.stringify(options.body) : undefined,
  })

  const data = await res.json().catch(() => ({ ok: false, error: `HTTP ${res.status}` }))
  if (!res.ok) {
    const err = new Error(data.error || `请求失败 (HTTP ${res.status})`) as Error & { status?: number }
    err.status = res.status
    throw err
  }
  return data as T
}

export function connectMetricsStream(
  onMetrics: (snap: SysInfoSnapshot) => void,
  onStatus?: (connected: boolean) => void,
): () => void {
  const url = sessionToken
    ? `/api/stream/metrics?token=${encodeURIComponent(sessionToken)}`
    : '/api/stream/metrics'
  const es = new EventSource(url)
  es.addEventListener('metrics', (ev) => {
    try {
      const snap = JSON.parse((ev as MessageEvent).data) as SysInfoSnapshot
      onMetrics(snap)
      onStatus?.(true)
    } catch {
      // ignore malformed frame
    }
  })
  es.onerror = () => {
    onStatus?.(false)
  }
  return () => es.close()
}

export function formatBytes(bytes: number): string {
  if (!bytes || bytes <= 0) return '0 B'
  const units = ['B', 'KB', 'MB', 'GB', 'TB']
  const idx = Math.min(units.length - 1, Math.floor(Math.log(bytes) / Math.log(1024)))
  const val = bytes / Math.pow(1024, idx)
  return `${val.toFixed(idx >= 2 ? 1 : 0)} ${units[idx]}`
}

export function formatUptime(sec: number): string {
  const s = Math.max(0, Math.floor(sec || 0))
  const d = Math.floor(s / 86400)
  const h = Math.floor((s % 86400) / 3600)
  const m = Math.floor((s % 3600) / 60)
  if (d > 0) return `${d}天 ${h}小时 ${m}分`
  if (h > 0) return `${h}小时 ${m}分`
  return `${m}分 ${s % 60}秒`
}
