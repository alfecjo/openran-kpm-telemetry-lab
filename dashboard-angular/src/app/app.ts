import { environment } from '../environments/environment';
import { Component, OnInit, OnDestroy, signal, computed, inject, PLATFORM_ID } from '@angular/core';
import { CommonModule, isPlatformBrowser } from '@angular/common';

export type DiagnosisCode = 'NORMAL' | 'CELL_CONGESTION' | 'RF_INTERFERENCE' | 'SLA_BREACH_UNKNOWN_CAUSE' | 'INSUFFICIENT_DATA';

export interface KpmTelemetryEventDto {
  schemaVersion: string;
  eventId: string;
  sourceNodeId?: string;
  measurementTimestampMs: number;
  e2IndicationLatencyUs?: number;
  ueId: number;
  rawMetrics: {
    throughputDlKbps: number | null;
    throughputUlKbps: number | null;
    prbDlUsed: number | null;
    prbDlAvailable: number | null;
    prbUlUsed: number | null;
    prbUlAvailable: number | null;
    sinrDb: number | null;
    cqi: number | null;
    blerDl: number | null;
    rlcPacketDropRateDl: number | null;
    packetSuccessRateUl: number | null;
  };
  derivedMetrics?: {
    prbDlUsagePct: number | null;
    prbUlUsagePct: number | null;
  };
  evaluation: {
    slaThresholdDlKbps: number;
    diagnosis: DiagnosisCode;
    evidence: string;
  };
}

export interface RicControlActionDto {
  actionId: string;
  correlationId: string;
  ueId: number;
  cellId?: string;
  policyId?: string;
  triggerReason: string;
  actionType: string;
  payloadSent: string;
  requestStatus: string;
  executionResult: string | null;
  beforeMetricsJson: string | null;
  afterMetricsJson: string | null;
  createdAtMs: number;
  completedAtMs: number | null;
}

@Component({
  selector: 'app-root',
  standalone: true,
  imports: [CommonModule],
  template: `
    <div class="dashboard-container">
      <header class="topbar">
        <div>
          <h1>Open RAN Near-RT RIC — Closed-Loop KPM + E2SM-RC <span class="version-tag">v2.1.0</span></h1>
          <p class="subtitle">Telemetria E2SM-KPM, Diagnóstico de Causa Raiz & Controle Determinístico E2SM-RC (ARM64)</p>
        </div>
        <div class="connection-badge" [class.connected]="isConnected()">
          <span class="dot"></span>
          {{ isConnected() ? 'SSE Stream Ativo (Spring Boot 21)' : 'Conectando ao RIC...' }}
        </div>
      </header>

      @if (latestEvent(); as current) {
        <section class="kpi-grid">
          <div class="kpi-card"
               [class.degraded]="isCritical(current.evaluation.diagnosis)"
               [class.warning]="current.evaluation.diagnosis === 'SLA_BREACH_UNKNOWN_CAUSE' || current.evaluation.diagnosis === 'INSUFFICIENT_DATA'">
            <span class="kpi-label">Diagnóstico KPM (UE {{ current.ueId }})</span>
            <strong class="kpi-value">{{ current.evaluation.diagnosis }}</strong>
            <span class="kpi-foot">Limiar SLA: {{ current.evaluation.slaThresholdDlKbps }} kbps</span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Throughput Download (DRB.UEThpDl)</span>
            <strong class="kpi-value">
              {{ (current.rawMetrics.throughputDlKbps ?? 0) | number:'1.2-2' }} <small>kbps</small>
            </strong>
            <span class="kpi-foot">Média Móvel: {{ avgDlKbps() | number:'1.2-2' }} kbps</span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Throughput Upload (DRB.UEThpUl)</span>
            <strong class="kpi-value">
              {{ (current.rawMetrics.throughputUlKbps ?? 0) | number:'1.2-2' }} <small>kbps</small>
            </strong>
            <span class="kpi-foot">
              PRB DL: {{ current.derivedMetrics?.prbDlUsagePct != null ? (current.derivedMetrics!.prbDlUsagePct | number:'1.1-1') + '%' : 'N/A' }}
            </span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Eficácia Controle E2SM-RC</span>
            <strong class="kpi-value">{{ rcEfficacyRate() | number:'1.0-1' }}%</strong>
            <span class="kpi-foot">Conformidade SLA: {{ slaCompliance() | number:'1.0-1' }}% ({{ events().length }} amostras) • {{ controlActions().length }} ações RC</span>
          </div>
        </section>

        <section class="alert-banner"
                 [class.alert-danger]="isCritical(current.evaluation.diagnosis)"
                 [class.alert-warning]="current.evaluation.diagnosis === 'SLA_BREACH_UNKNOWN_CAUSE' || current.evaluation.diagnosis === 'INSUFFICIENT_DATA'">
          <strong>Evidência E2SM-KPM ({{ current.sourceNodeId || 'E2-Node' }}):</strong>
          {{ current.evaluation.evidence }}
        </section>
      } @else {
        <div class="empty-state">
          Aguardando pacotes E2SM-KPM do Near-RT RIC... Verifique se a xApp C++ e o Spring Boot estão ativos.
        </div>
      }

      <!-- SEÇÃO MISSÃO 2: AUDITORIA DE CONTROLE E2SM-RC -->
      <section class="history-section">
        <div class="section-header">
          <h2>Auditoria de Controle E2SM-RC — Malha Fechada (Últimas {{ controlActions().length }} intervenções)</h2>
          <span class="rc-badge">Style 1: Radio Bearer Control (QoS Flow Mapping)</span>
        </div>

        @if (controlActions().length > 0) {
          <div class="table-wrapper">
            <table>
              <thead>
                <tr>
                  <th>Horário</th>
                  <th>UE ID</th>
                  <th>Ação E2SM-RC</th>
                  <th>Gatilho</th>
                  <th>Protocolo E2</th>
                  <th>Antes → Depois</th>
                  <th>Eficácia RAN</th>
                  <th>Estado Final</th>
                </tr>
              </thead>
              <tbody>
                @for (act of controlActions(); track act.actionId) {
                  <tr [class.row-rollback]="act.executionResult === 'ROLLED_BACK'">
                    <td>{{ act.createdAtMs | date:'HH:mm:ss.SSS' }}</td>
                    <td>{{ act.ueId }}</td>
                    <td><strong>{{ act.actionType }}</strong></td>
                    <td>{{ act.triggerReason }}</td>
                    <td>
                      <span class="pill" [class.pill-danger]="act.requestStatus !== 'ACKED'">
                        {{ act.requestStatus }}
                      </span>
                    </td>
                    <td class="metrics-diff">{{ formatBeforeAfter(act) }}</td>
                    <td>
                      <span class="pill"
                            [class.pill-warning]="getEfficacy(act) === 'PENDING' || getEfficacy(act) === 'UNCHANGED' || getEfficacy(act) === 'NO_EFFECT'"
                            [class.pill-danger]="getEfficacy(act) === 'DEGRADED' || getEfficacy(act) === 'NOT_APPLIED'"
                            [class.pill-rollback]="getEfficacy(act).startsWith('REVERTED')">
                        {{ getEfficacy(act) }}
                      </span>
                    </td>
                    <td>
                      <span class="pill"
                            [class.pill-warning]="act.executionResult === 'OBSERVING' || act.executionResult === 'PENDING'"
                            [class.pill-danger]="act.executionResult === 'FAILED'"
                            [class.pill-rollback]="act.executionResult === 'ROLLED_BACK'">
                        {{ act.executionResult || 'OBSERVING' }}
                      </span>
                    </td>
                  </tr>
                }
              </tbody>
            </table>
          </div>
        } @else {
          <div class="empty-rc">
            Nenhuma intervenção E2SM-RC disparada ainda. O controlador atua após 3 amostras consecutivas abaixo do SLA.
          </div>
        }
      </section>

      <!-- SEÇÃO MISSÃO 1: HISTÓRICO DE TELEMETRIA KPM -->
      <section class="history-section">
        <h2>Histórico de Telemetria E2SM-KPM (Últimas {{ events().length }} amostras)</h2>
        <div class="table-wrapper">
          <table>
            <thead>
              <tr>
                <th>Horário</th>
                <th>UE ID</th>
                <th>DL (kbps)</th>
                <th>UL (kbps)</th>
                <th>PRB DL</th>
                <th>Diagnóstico</th>
                <th>Evidência Técnica</th>
              </tr>
            </thead>
            <tbody>
              @for (item of events(); track item.eventId) {
                <tr [class.row-degraded]="isCritical(item.evaluation.diagnosis)"
                    [class.row-warning]="item.evaluation.diagnosis === 'SLA_BREACH_UNKNOWN_CAUSE' || current.evaluation.diagnosis === 'INSUFFICIENT_DATA'">
                  <td>{{ item.measurementTimestampMs | date:'HH:mm:ss.SSS' }}</td>
                  <td>{{ item.ueId }}</td>
                  <td><strong>{{ (item.rawMetrics.throughputDlKbps ?? 0) | number:'1.2-2' }}</strong></td>
                  <td>{{ (item.rawMetrics.throughputUlKbps ?? 0) | number:'1.2-2' }}</td>
                  <td>
                    {{ item.derivedMetrics?.prbDlUsagePct != null ? (item.derivedMetrics!.prbDlUsagePct | number:'1.1-1') + '%' : '—' }}
                  </td>
                  <td>
                    <span class="pill"
                          [class.pill-danger]="isCritical(item.evaluation.diagnosis)"
                          [class.pill-warning]="item.evaluation.diagnosis === 'SLA_BREACH_UNKNOWN_CAUSE' || current.evaluation.diagnosis === 'INSUFFICIENT_DATA'">
                      {{ item.evaluation.diagnosis }}
                    </span>
                  </td>
                  <td>{{ item.evaluation.evidence }}</td>
                </tr>
              }
            </tbody>
          </table>
        </div>
      </section>
    </div>
  `,
  styles: [`
    :host { display: block; background: #0f172a; color: #f8fafc; min-height: 100vh; font-family: system-ui, -apple-system, sans-serif; }
    .dashboard-container { max-width: 1280px; margin: 0 auto; padding: 24px; }
    .topbar { display: flex; justify-content: space-between; align-items: center; border-bottom: 1px solid #1e293b; padding-bottom: 16px; margin-bottom: 24px; flex-wrap: wrap; gap: 12px; }
    h1 { margin: 0; font-size: 1.45rem; color: #38bdf8; display: flex; align-items: center; gap: 10px; }
    .version-tag { font-size: 0.75rem; background: #1e293b; color: #38bdf8; border: 1px solid #334155; padding: 2px 8px; border-radius: 6px; }
    .subtitle { margin: 4px 0 0; color: #94a3b8; font-size: 0.9rem; }
    .connection-badge { display: flex; align-items: center; gap: 8px; background: #1e293b; padding: 8px 14px; border-radius: 999px; font-size: 0.85rem; color: #94a3b8; }
    .connection-badge.connected { color: #4ade80; border: 1px solid rgba(74, 222, 128, 0.3); }
    .dot { width: 8px; height: 8px; border-radius: 50%; background: #64748b; }
    .connected .dot { background: #4ade80; box-shadow: 0 0 8px #4ade80; }
.kpi-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(230px, 1fr)); gap: 16px; margin-bottom: 20px; }
.kpi-card { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 18px; display: flex; flex-direction: column; gap: 6px; }
.kpi-card.degraded { border-color: #ef4444; background: rgba(127, 29, 29, 0.25); }
.kpi-card.warning { border-color: #f59e0b; background: rgba(120, 53, 15, 0.22); }
.kpi-label { font-size: 0.8rem; color: #94a3b8; text-transform: uppercase; letter-spacing: 0.04em; }
.kpi-value { font-size: 1.55rem; color: #f8fafc; word-break: break-word; }
.kpi-card.degraded .kpi-value { color: #f87171; }
.kpi-card.warning .kpi-value { color: #fbbf24; }
.kpi-foot { font-size: 0.8rem; color: #64748b; }
.alert-banner { background: rgba(16, 185, 129, 0.15); border-left: 4px solid #10b981; padding: 14px 18px; border-radius: 8px; margin-bottom: 24px; font-size: 0.95rem; }
.alert-banner.alert-danger { background: rgba(239, 68, 68, 0.15); border-left-color: #ef4444; color: #fecaca; }
.alert-banner.alert-warning { background: rgba(245, 158, 11, 0.15); border-left-color: #f59e0b; color: #fde68a; }
.history-section { margin-bottom: 28px; }
.section-header { display: flex; justify-content: space-between; align-items: center; flex-wrap: wrap; gap: 8px; margin-bottom: 12px; }
.history-section h2 { font-size: 1.1rem; margin: 0 0 12px; color: #cbd5e1; }
.section-header h2 { margin-bottom: 0; }
.rc-badge { font-size: 0.78rem; background: rgba(56, 189, 248, 0.15); color: #38bdf8; border: 1px solid rgba(56, 189, 248, 0.35); padding: 4px 10px; border-radius: 999px; }
.table-wrapper { overflow-x: auto; overflow-y: auto; max-height: 250px; background: #1e293b; border-radius: 12px; border: 1px solid #334155; }
table { width: 100%; border-collapse: collapse; text-align: left; font-size: 0.88rem; }
th, td { padding: 11px 14px; border-bottom: 1px solid #334155; }
th { position: sticky; top: 0; z-index: 2; background: #0f172a; color: #94a3b8; font-weight: 600; box-shadow: 0 1px 0 #334155; }
.row-degraded { background: rgba(239, 68, 68, 0.08); }
.row-warning { background: rgba(245, 158, 11, 0.06); }
.row-rollback { background: rgba(168, 85, 247, 0.08); }
.metrics-diff { font-family: ui-monospace, monospace; font-size: 0.82rem; color: #e2e8f0; white-space: nowrap; }
.pill { padding: 3px 10px; border-radius: 999px; font-size: 0.74rem; font-weight: 600; background: rgba(16, 185, 129, 0.2); color: #34d399; white-space: nowrap; }
.pill-danger { background: rgba(239, 68, 68, 0.25); color: #f87171; }
.pill-warning { background: rgba(245, 158, 11, 0.25); color: #fbbf24; }
.pill-rollback { background: rgba(168, 85, 247, 0.25); color: #c084fc; }
.empty-state, .empty-rc { text-align: center; padding: 28px; background: #1e293b; border-radius: 12px; border: 1px dashed #334155; color: #94a3b8; margin-bottom: 16px; }
`]
})
export class App implements OnInit, OnDestroy {
  private platformId = inject(PLATFORM_ID);
  private kpmEventSource?: EventSource;
  private rcEventSource?: EventSource;

  events = signal<KpmTelemetryEventDto[]>([]);
  controlActions = signal<RicControlActionDto[]>([]);
  isConnected = signal<boolean>(false);

  latestEvent = computed(() => this.events()[0] ?? null);
  slaCompliance = computed(() => {
    const validSamples = this.events().filter(e => e.rawMetrics.throughputDlKbps != null);
    if (validSamples.length === 0) return 100;
    const compliant = validSamples.filter(
      e => (e.rawMetrics.throughputDlKbps ?? 0) >= e.evaluation.slaThresholdDlKbps
    ).length;
    return (compliant / validSamples.length) * 100;
  });

  rcEfficacyRate = computed(() => {
    const evaluated = this.controlActions().filter(
      a => a.actionType === 'RC_STYLE1_QOS_FLOW_MAPPING' &&
           a.executionResult !== 'OBSERVING' &&
           a.executionResult !== 'PENDING'
    );
    if (evaluated.length === 0) return 0;
    const improved = evaluated.filter(a => this.getEfficacy(a) === 'IMPROVED').length;
    return (improved / evaluated.length) * 100;
  });
  avgDlKbps = computed(() => {
    const list = this.events();
    if (list.length === 0) return 0;
    const sum = list.reduce((acc, item) => acc + (item.rawMetrics.throughputDlKbps ?? 0), 0);
    return sum / list.length;
  });

  isCritical(diagnosis: DiagnosisCode): boolean {
    return diagnosis === 'CELL_CONGESTION' || diagnosis === 'RF_INTERFERENCE';
  }

  getEfficacy(act: RicControlActionDto): string {
    try {
      const after = act.afterMetricsJson ? JSON.parse(act.afterMetricsJson) : null;
      if (after && after.efficacy) {
        return after.efficacy;
      }
      if (act.executionResult === 'IMPROVED' || act.executionResult === 'DEGRADED') {
        return act.executionResult;
      }
      if (act.executionResult === 'NO_EFFECT') {
        return 'UNCHANGED';
      }
      if (act.executionResult === 'ROLLED_BACK') {
        return 'REVERTED_QFI_1';
      }
      return 'PENDING';
    } catch {
      return 'PENDING';
    }
  }

  formatBeforeAfter(act: RicControlActionDto): string {
    try {
      const before = act.beforeMetricsJson ? JSON.parse(act.beforeMetricsJson) : null;
      const after = act.afterMetricsJson ? JSON.parse(act.afterMetricsJson) : null;
      const bStr = before && before.dl_kbps != null ? Number(before.dl_kbps).toFixed(2) + ' kbps' : '—';
      if (!after || after.dl_kbps == null) {
        return act.executionResult === 'ROLLED_BACK'
          ? bStr + ' → revertido (QFI=1)'
          : bStr + ' → aguardando...';
      }
      const aStr = Number(after.dl_kbps).toFixed(2) + ' kbps';
      const delta = after.delta_pct != null
        ? ' (' + (Number(after.delta_pct) >= 0 ? '+' : '') + Number(after.delta_pct).toFixed(1) + '%)'
        : '';
      return bStr + ' → ' + aStr + delta;
    } catch {
      return '—';
    }
  }

  ngOnInit(): void {
    if (!isPlatformBrowser(this.platformId)) return;

    const baseUrl = environment.apiUrl;
    const rcBaseUrl = baseUrl.replace('/telemetry', '/control-actions');

    fetch(baseUrl)
      .then(res => res.json())
      .then((data: KpmTelemetryEventDto[]) => this.events.set(data))
      .catch(() => { });

    this.kpmEventSource = new EventSource(baseUrl + '/stream');
    this.kpmEventSource.onopen = () => this.isConnected.set(true);
    this.kpmEventSource.onerror = () => this.isConnected.set(false);
    this.kpmEventSource.addEventListener('kpm-event', (msg: MessageEvent) => {
      const incoming: KpmTelemetryEventDto = JSON.parse(msg.data);
      this.events.update(current => [incoming, ...current].slice(0, 50));
    });

    fetch(rcBaseUrl)
      .then(res => res.json())
      .then((data: RicControlActionDto[]) => this.controlActions.set(data))
      .catch(() => { });

    this.rcEventSource = new EventSource(rcBaseUrl + '/stream');
    this.rcEventSource.addEventListener('rc-action-event', (msg: MessageEvent) => {
      const incoming: RicControlActionDto = JSON.parse(msg.data);
      this.controlActions.update(current => {
        const idx = current.findIndex(a => a.actionId === incoming.actionId);
        if (idx >= 0) {
          const copy = [...current];
          copy[idx] = incoming;
          return copy;
        }
        return [incoming, ...current].slice(0, 30);
      });
    });
  }

  ngOnDestroy(): void {
    this.kpmEventSource?.close();
    this.rcEventSource?.close();
  }
}
