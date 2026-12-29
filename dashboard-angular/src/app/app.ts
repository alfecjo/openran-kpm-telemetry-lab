
import { environment } from '../environments/environment';
import {
  Component,
  OnInit,
  OnDestroy,
  signal,
  computed,
  inject,
  PLATFORM_ID
} from '@angular/core';
import { CommonModule, isPlatformBrowser } from '@angular/common';
import { FormsModule } from '@angular/forms';

export type DiagnosisCode =
  | 'NORMAL'
  | 'CELL_CONGESTION'
  | 'RF_INTERFERENCE'
  | 'SLA_BREACH_UNKNOWN_CAUSE'
  | 'INSUFFICIENT_DATA';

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

export interface A1PolicyDto {
  policyId: string;
  policyName: string;
  slaMinDlKbps: number;
  triggerSamples: number;
  verifySamples: number;
  cooldownMs: number;
  controlEnabled: boolean;
  targetUeId: number | null;
  enforcementStatus: string;
  updatedAtMs: number | null;
  enforcedAtMs: number | null;
}

@Component({
  selector: 'app-root',
  standalone: true,
  imports: [CommonModule, FormsModule],
  template: `
    <div class="dashboard-container">
      <header class="topbar">
        <div>
          <h1>
            Open RAN Near-RT RIC — Closed-Loop KPM + E2SM-RC + A1
            <span class="version-tag">v5.1.0</span>
          </h1>
          <p class="subtitle">
            Telemetria E2SM-KPM, Controle Determinístico E2SM-RC
            & Governança de Políticas Non-RT RIC A1 (ARM64)
          </p>
        </div>

        <div class="ue-selector">
            <label for="ueFilter">Contexto UE:</label>
            <select id="ueFilter" [ngModel]="selectedUeId()" (ngModelChange)="onSelectUe($event)">
              <option [ngValue]="null">Todos os UEs ({{ availableUes().length }} ativos)</option>
              @for (uid of availableUes(); track uid) {
                <option [ngValue]="uid">UE {{ uid }}</option>
              }
            </select>
          </div>
          <div class="header-controls">
          <div class="connection-badge" [class.connected]="isConnected()">
          <span class="dot"></span>
          {{
            isConnected()
              ? 'SSE Stream Ativo (Spring Boot 21)'
              : 'Conectando ao RIC...'
          }}
        </div>
        </div>
      </header>

      <section class="a1-panel">
        <div class="a1-header">
          <div>
            <h2>Non-RT RIC — Governança de Políticas A1 (A1-P)</h2>
            <p class="a1-sub">
              (Altere os objetivos de intenção em tempo real sem
              recompilar ou reiniciar a xApp C++17.)
            </p>
          </div>

          <div class="a1-status-group">
            <span
              class="pill"
              [class.pill-success]="a1Policy().enforcementStatus === \'ENFORCED\'" [class.pill-warning]="a1Policy().enforcementStatus !== 'ENFORCED'"
            >
              {{
                a1Policy().enforcementStatus === 'ENFORCED'
                  ? 'A1 ENFORCED NA XAPP'
                  : 'SINCRONIZANDO A1...'
              }}
            </span>

            <div class="presets">
              <button
                type="button"
                class="btn-preset"
                (click)="applyPreset(
                  '5G SA eMBB Downlink SLA Policy',
                  2000.0, 3, 3, 15000, true
                )"
              >
                eMBB 5G SA (2.000 kbps)
              </button>

              <button
                type="button"
                class="btn-preset"
                (click)="applyPreset(
                  'High-Priority Enterprise SLA',
                  10000.0, 2, 3, 10000, true
                )"
              >
                Slice Crítico (10.000 kbps)
              </button>

              <button
                type="button"
                class="btn-preset btn-obs"
                (click)="applyPreset(
                  'Maintenance Observation Mode',
                  2000.0, 3, 3, 15000, false
                )"
              >
                Somente Observação
              </button>
            </div>
          </div>
        </div>

        <div class="a1-form-grid">
          <label>
            <span>Política Ativa</span>
            <input
              type="text"
              [ngModel]="a1Policy().policyName"
              (ngModelChange)="updatePolicyField('policyName', $event)"
            />
          </label>

          <label>
            <span>Escopo A1 (UE Alvo)</span>
            <select [(ngModel)]="a1Policy().targetUeId">
              <option [ngValue]="null">Toda a Célula (Todos os UEs)</option>
              @for (uid of availableUes(); track uid) {
                <option [ngValue]="uid">Apenas UE {{ uid }}</option>
              }
            </select>
          </label>
          <label>
            <span>Limiar SLA DL (kbps)</span>
            <input
              type="number"
              step="0.5"
              min="0.5"
              [ngModel]="a1Policy().slaMinDlKbps"
              (ngModelChange)="updatePolicyField('slaMinDlKbps', $event)" (input)="updatePolicyField('slaMinDlKbps', $any($event.target).value)"
            />
          </label>

          <label>
            <span>Gatilho (Amostras)</span>
            <input
              type="number"
              min="1"
              max="20"
              [ngModel]="a1Policy().triggerSamples"
              (ngModelChange)="updatePolicyField('triggerSamples', $event)" (input)="updatePolicyField('triggerSamples', $any($event.target).value)"
            />
          </label>

          <label>
            <span>Janela Verificação</span>
            <input
              type="number"
              min="1"
              max="20"
              [ngModel]="a1Policy().verifySamples"
              (ngModelChange)="updatePolicyField('verifySamples', $event)" (input)="updatePolicyField('verifySamples', $any($event.target).value)"
            />
          </label>

          <label>
            <span>Cooldown Base (ms)</span>
            <input
              type="number"
              step="1000"
              min="1000"
              [ngModel]="a1Policy().cooldownMs"
              (ngModelChange)="updatePolicyField('cooldownMs', $event)" (input)="updatePolicyField('cooldownMs', $any($event.target).value)"
            />
          </label>

          <label class="checkbox-field">
            <span>Atuação E2SM-RC</span>
            <div class="toggle-row">
              <input
                type="checkbox"
                [ngModel]="a1Policy().controlEnabled"
                (ngModelChange)="updatePolicyField('controlEnabled', $event)"
              />
              <strong>
                {{
                  a1Policy().controlEnabled
                    ? 'Malha Fechada Ativa'
                    : 'Desativada (Observação)'
                }}
              </strong>
            </div>
          </label>

          <div class="a1-submit">
            <button
              type="button"
              class="btn-primary"
              [disabled]="isSavingPolicy()"
              (click)="savePolicy()"
            >
              {{
                isSavingPolicy()
                  ? 'Aplicando...'
                  : 'Publicar Política A1'
              }}
            </button>
          </div>
        </div>
      </section>

      @if (latestEvent(); as current) {
        <section class="kpi-grid">
          <div
            class="kpi-card"
            [class.degraded]="isCritical(current.evaluation.diagnosis)"
            [class.warning]="isWarning(current.evaluation.diagnosis)"
          >
            <span class="kpi-label">
              Diagnóstico KPM (UE {{ current.ueId }})
            </span>

            <strong class="kpi-value">
              {{ current.evaluation.diagnosis }}
            </strong>

            <span class="kpi-foot">
              Limiar SLA A1:
              {{ current.evaluation.slaThresholdDlKbps }} kbps
            </span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">
              Throughput Download (DRB.UEThpDl)
            </span>

            <strong class="kpi-value">
              {{
                current.rawMetrics.throughputDlKbps != null
                  ? (current.rawMetrics.throughputDlKbps | number:'1.2-2')
                  : 'N/A'
              }}
              <small>kbps</small>
            </strong>

            <span class="kpi-foot">
              Média Móvel: {{ avgDlKbps() | number:'1.2-2' }} kbps
            </span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">
              Throughput Upload (DRB.UEThpUl)
            </span>

            <strong class="kpi-value">
              {{
                current.rawMetrics.throughputUlKbps != null
                  ? (current.rawMetrics.throughputUlKbps | number:'1.2-2')
                  : 'N/A'
              }}
              <small>kbps</small>
            </strong>

            <span class="kpi-foot">
              PRB DL: {{ current.derivedMetrics?.prbDlUsagePct != null ? (current.derivedMetrics!.prbDlUsagePct | number:'1.1-1') + '%' : (current.rawMetrics.prbDlUsed != null ? (current.rawMetrics.prbDlUsed | number:'1.0-0') + ' PRBs (cap. N/A)' : 'N/A') }}
            </span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Eficácia Controle E2SM-RC</span>
            <strong class="kpi-value">{{ rcEfficacyStats().rate | number:'1.0-1' }}%</strong>
            <span class="kpi-foot">
              {{ rcEfficacyStats().improved }}/{{ rcEfficacyStats().evaluated }} avaliadas ({{ rcEfficacyStats().excluded }} excluídas: rollback/obs) • SLA: {{ slaCompliance() | number:'1.0-1' }}%
            </span>
          </div>
        </section>

        <section
          class="alert-banner"
          [class.alert-danger]="isCritical(current.evaluation.diagnosis)"
          [class.alert-warning]="isWarning(current.evaluation.diagnosis)"
        >
          <strong>
            Evidência E2SM-KPM
            ({{ current.sourceNodeId || 'E2-Node' }}):
          </strong>
          {{ current.evaluation.evidence }}
        </section>
      } @else {
        <div class="empty-state">
          Aguardando pacotes E2SM-KPM do Near-RT RIC...
          Verifique se a xApp C++ e o Spring Boot estão ativos.
        </div>
      }

      <section class="history-section">
        <div class="section-header">
          <h2>
            Auditoria de Controle E2SM-RC — Malha Fechada
            (Últimas {{ filteredActions().length }} intervenções)
          </h2>

          <span class="rc-badge">
            Style 2: Radio Resource Allocation (Slice PRB Quota)
          </span>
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
                @for (act of filteredActions(); track act.actionId) {
                  <tr
                    [class.row-rollback]="act.executionResult === 'ROLLED_BACK'"
                  >
                    <td>
                      {{ act.createdAtMs | date:'HH:mm:ss.SSS' }}
                    </td>

                    <td>{{ act.ueId }}</td>

                    <td>
                      <strong>{{ act.actionType }}</strong>
                    </td>

                    <td>{{ act.triggerReason }}</td>

                    <td>
                      <span
                        class="pill"
                        [class.pill-success]="act.requestStatus === \'ACKED\'" [class.pill-danger]="act.requestStatus !== 'ACKED'"
                      >
                        {{ act.requestStatus }}
                      </span>
                    </td>

                    <td class="metrics-diff">
                      {{ formatBeforeAfter(act) }}
                    </td>

                    <td>
                      <span
                        class="pill"
                        [class.pill-warning]="
                          getEfficacy(act) === 'PENDING' ||
                          getEfficacy(act) === 'PENDING_VERIFY' ||
                          getEfficacy(act) === 'UNCHANGED' ||
                          getEfficacy(act) === 'NO_EFFECT'
                        "
                        [class.pill-danger]="
                          getEfficacy(act) === 'DEGRADED' ||
                          getEfficacy(act) === 'NOT_APPLIED' ||
                          getEfficacy(act) === 'REVERTED_LOW_DL'
                        "
                        [class.pill-rollback]="
                          getEfficacy(act) === 'REVERTED_VERIFIED'
                        "
                      >
                        {{ getEfficacy(act) }}
                      </span>
                    </td>

                    <td>
                      <span class="pill"
                            [class.pill-success]="act.executionResult === 'EXECUTED'"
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
            Nenhuma intervenção E2SM-RC disparada ainda.
            O controlador atua conforme a Política A1 ativa.
          </div>
        }
      </section>

      <section class="history-section">
        <div class="section-header">
          <h2>
            Histórico de Telemetria E2SM-KPM
            (Últimas {{ filteredEvents().length }} amostras)
          </h2>
        </div>

        @if (events().length > 0) {
          <div class="table-wrapper">
            <table>
              <thead>
                <tr>
                  <th>Horário</th>
                  <th>UE ID</th>
                  <th>DL (kbps)</th>
                  <th>UL (kbps)</th>
                  <th>PRB DL (Usados)</th>
                  <th>Diagnóstico</th>
                  <th>Evidência Técnica</th>
                </tr>
              </thead>

              <tbody>
                @for (item of filteredEvents(); track item.eventId) {
                  <tr>
                    <td>
                      {{ item.measurementTimestampMs | date:'HH:mm:ss.SSS' }}
                    </td>

                    <td>{{ item.ueId }}</td>

                    <td>
                      {{
                        item.rawMetrics.throughputDlKbps != null
                          ? (item.rawMetrics.throughputDlKbps | number:'1.2-2')
                          : '—'
                      }}
                    </td>

                    <td>
                      {{
                        item.rawMetrics.throughputUlKbps != null
                          ? (item.rawMetrics.throughputUlKbps | number:'1.2-2')
                          : '—'
                      }}
                    </td>

                    <td>
                      {{ item.derivedMetrics?.prbDlUsagePct != null ? (item.derivedMetrics!.prbDlUsagePct | number:'1.1-1') + '%' : (item.rawMetrics.prbDlUsed != null ? (item.rawMetrics.prbDlUsed | number:'1.0-0') + ' PRBs' : '—') }}
                    </td>

                    <td>{{ item.evaluation.diagnosis }}</td>

                    <td>{{ item.evaluation.evidence }}</td>
                  </tr>
                }
              </tbody>
            </table>
          </div>
        } @else {
          <div class="empty-state">
            Aguardando amostras de telemetria E2SM-KPM...
          </div>
        }
      </section>
    </div>
  `,
  styles: [`
    :host {
      display: block;
      background: #0f172a;
      color: #f8fafc;
      min-height: 100vh;
      font-family: system-ui, -apple-system, sans-serif;
    }

    .dashboard-container {
      max-width: 1320px;
      margin: 0 auto;
      padding: 24px;
    }

    .topbar {
      display: flex;
      justify-content: space-between;
      align-items: center;
      border-bottom: 1px solid #1e293b;
      padding-bottom: 16px;
      margin-bottom: 20px;
      flex-wrap: wrap;
      gap: 12px;
    }

    h1 {
      margin: 0;
      font-size: 1.4rem;
      color: #38bdf8;
      display: flex;
      align-items: center;
      gap: 10px;
    }

    .version-tag {
      font-size: 0.75rem;
      background: #1e293b;
      color: #38bdf8;
      border: 1px solid #334155;
      padding: 2px 8px;
      border-radius: 6px;
    }

    .subtitle {
      margin: 4px 0 0;
      color: #94a3b8;
      font-size: 0.9rem;
    }

    .header-controls { display: flex; align-items: center; gap: 12px; flex-wrap: wrap; }
    .ue-selector { display: flex; align-items: center; gap: 8px; background: #1e293b; padding: 6px 12px; border-radius: 999px; border: 1px solid #334155; font-size: 0.85rem; }
    .ue-selector label { color: #94a3b8; }
    .ue-selector select, .a1-form-grid select { background: #0f172a; color: #f8fafc; border: 1px solid #334155; border-radius: 6px; padding: 5px 8px; font-size: 0.84rem; }
    .connection-badge {
      display: flex;
      align-items: center;
      gap: 8px;
      background: #1e293b;
      padding: 8px 14px;
      border-radius: 999px;
      font-size: 0.85rem;
      color: #94a3b8;
    }

    .connection-badge.connected {
      color: #4ade80;
      border: 1px solid rgba(74, 222, 128, 0.3);
    }

    .dot {
      width: 8px;
      height: 8px;
      border-radius: 50%;
      background: #64748b;
    }

    .connected .dot {
      background: #4ade80;
      box-shadow: 0 0 8px #4ade80;
    }

    .a1-panel {
      background: #1e293b;
      border: 1px solid #334155;
      border-radius: 12px;
      padding: 18px 20px;
      margin-bottom: 20px;
    }

    .a1-header {
      display: flex;
      justify-content: space-between;
      align-items: center;
      flex-wrap: wrap;
      gap: 12px;
      margin-bottom: 14px;
    }

    .a1-header h2 {
      margin: 0;
      font-size: 1.05rem;
      color: #38bdf8;
    }

    .a1-sub {
      margin: 2px 0 0;
      font-size: 0.82rem;
      color: #94a3b8;
    }

    .a1-status-group {
      display: flex;
      align-items: center;
      gap: 10px;
      flex-wrap: wrap;
    }

    .presets {
      display: flex;
      gap: 6px;
      flex-wrap: wrap;
    }

    .btn-preset {
      background: #0f172a;
      color: #cbd5e1;
      border: 1px solid #334155;
      border-radius: 6px;
      padding: 5px 10px;
      font-size: 0.78rem;
      cursor: pointer;
    }

    .btn-preset:hover {
      border-color: #38bdf8;
      color: #38bdf8;
    }

    .btn-obs:hover {
      border-color: #f59e0b;
      color: #fbbf24;
    }

    .a1-form-grid {
      display: grid;
      grid-template-columns: 2fr repeat(4, 1fr) 1.5fr auto;
      gap: 12px;
      align-items: end;
    }

    @media (max-width: 1024px) {
      .a1-form-grid {
        grid-template-columns: repeat(auto-fit, minmax(160px, 1fr));
      }
    }

    .a1-form-grid label {
      display: flex;
      flex-direction: column;
      gap: 4px;
      font-size: 0.78rem;
      color: #94a3b8;
    }

    .a1-form-grid input[type="text"],
    .a1-form-grid input[type="number"] {
      background: #0f172a;
      border: 1px solid #334155;
      color: #f8fafc;
      border-radius: 6px;
      padding: 7px 10px;
      font-size: 0.88rem;
    }

    .toggle-row {
      display: flex;
      align-items: center;
      gap: 8px;
      height: 34px;
      color: #f8fafc;
      font-size: 0.85rem;
    }

    .btn-primary {
      background: #0284c7;
      color: #fff;
      border: none;
      border-radius: 6px;
      padding: 8px 16px;
      font-weight: 600;
      font-size: 0.85rem;
      cursor: pointer;
      height: 34px;
    }

    .btn-primary:hover:not(:disabled) {
      background: #0369a1;
    }

    .btn-primary:disabled {
      opacity: 0.6;
      cursor: not-allowed;
    }

    .kpi-grid {
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(230px, 1fr));
      gap: 16px;
      margin-bottom: 20px;
    }

    .kpi-card {
      background: #1e293b;
      border: 1px solid #334155;
      border-radius: 12px;
      padding: 18px;
      display: flex;
      flex-direction: column;
      gap: 6px;
    }

    .kpi-card.degraded {
      border-color: #ef4444;
      background: rgba(127, 29, 29, 0.25);
    }

    .kpi-card.warning {
      border-color: #f59e0b;
      background: rgba(120, 53, 15, 0.22);
    }

    .kpi-label {
      font-size: 0.8rem;
      color: #94a3b8;
      text-transform: uppercase;
      letter-spacing: 0.04em;
    }

    .kpi-value { font-size: 1.08rem; color: #f8fafc; white-space: nowrap; }

    .kpi-card.degraded .kpi-value {
      color: #f87171;
    }

    .kpi-card.warning .kpi-value {
      color: #fbbf24;
    }

    .kpi-foot {
      font-size: 0.8rem;
      color: #64748b;
    }

    .alert-banner {
      background: rgba(16, 185, 129, 0.15);
      border-left: 4px solid #10b981;
      padding: 14px 18px;
      border-radius: 8px;
      margin-bottom: 24px;
      font-size: 0.95rem;
    }

    .alert-banner.alert-danger {
      background: rgba(239, 68, 68, 0.15);
      border-left-color: #ef4444;
      color: #fecaca;
    }

    .alert-banner.alert-warning {
      background: rgba(245, 158, 11, 0.15);
      border-left-color: #f59e0b;
      color: #fde68a;
    }

    .history-section {
      margin-bottom: 28px;
    }

    .section-header {
      display: flex;
      justify-content: space-between;
      align-items: center;
      flex-wrap: wrap;
      gap: 8px;
      margin-bottom: 12px;
    }

    .history-section h2 {
      font-size: 1.1rem;
      margin: 0 0 12px;
      color: #cbd5e1;
    }

    .section-header h2 {
      margin-bottom: 0;
    }

    .rc-badge {
      font-size: 0.78rem;
      background: rgba(56, 189, 248, 0.15);
      color: #38bdf8;
      border: 1px solid rgba(56, 189, 248, 0.35);
      padding: 4px 10px;
      border-radius: 999px;
    }

    .table-wrapper {
      overflow-x: auto;
      overflow-y: auto;
      max-height: 250px;
      background: #1e293b;
      border-radius: 12px;
      border: 1px solid #334155;
    }

    table {
      width: 100%;
      border-collapse: collapse;
      text-align: left;
      font-size: 0.88rem;
    }

    th, td {
      padding: 11px 14px;
      border-bottom: 1px solid #334155;
    }

    th {
      position: sticky;
      top: 0;
      z-index: 2;
      background: #0f172a;
      color: #94a3b8;
      font-weight: 600;
      box-shadow: 0 1px 0 #334155;
    }

    .row-degraded {
      background: rgba(239, 68, 68, 0.08);
    }

    .row-warning {
      background: rgba(245, 158, 11, 0.06);
    }

    .row-rollback {
      background: rgba(168, 85, 247, 0.08);
    }

    .metrics-diff {
      font-family: ui-monospace, monospace;
      font-size: 0.82rem;
      color: #e2e8f0;
      white-space: nowrap;
    }

    .pill { padding: 3px 10px; border-radius: 999px; font-size: 0.74rem; font-weight: 600; background: rgba(148, 163, 184, 0.2); color: #cbd5e1; white-space: nowrap; }
    .pill-success { background: rgba(16, 185, 129, 0.2); color: #34d399; }

    .pill-danger {
      background: rgba(239, 68, 68, 0.25);
      color: #f87171;
    }

    .pill-warning {
      background: rgba(245, 158, 11, 0.25);
      color: #fbbf24;
    }

    .pill-rollback {
      background: rgba(168, 85, 247, 0.25);
      color: #c084fc;
    }

    .empty-state,
    .empty-rc {
      text-align: center;
      padding: 28px;
      background: #1e293b;
      border-radius: 12px;
      border: 1px dashed #334155;
      color: #94a3b8;
      margin-bottom: 16px;
    }
  `]
})
export class App implements OnInit, OnDestroy {
  private readonly platformId = inject(PLATFORM_ID);

  events = signal<KpmTelemetryEventDto[]>([]);
  controlActions = signal<RicControlActionDto[]>([]);

  selectedUeId = signal<number | null>(null);
  isConnected = signal<boolean>(false);
  isSavingPolicy = signal<boolean>(false);

  private kpmEventSource?: EventSource;
  private rcEventSource?: EventSource;
  private a1EventSource?: EventSource;

  a1Policy = signal<A1PolicyDto>({
    policyId: 'SLA_DL_MIN_POLICY_V1',
    policyName: '5G SA eMBB Downlink SLA Policy',
    slaMinDlKbps: 6.0,
    triggerSamples: 3,
    verifySamples: 3,
    cooldownMs: 15000,
    controlEnabled: true,
    targetUeId: null,
    enforcementStatus: 'PENDING_SYNC',
    updatedAtMs: null,
    enforcedAtMs: null
  });

  availableUes = computed(() => {
    const ids = new Set<number>();
    this.events().forEach(e => ids.add(e.ueId));
    this.controlActions().forEach(a => ids.add(a.ueId));
    return Array.from(ids).sort((a, b) => a - b);
  });

  filteredEvents = computed(() => {
    const uid = this.selectedUeId();
    const list = this.events();
    return uid == null ? list : list.filter(e => e.ueId === uid);
  });

  filteredActions = computed(() => {
    const uid = this.selectedUeId();
    const list = this.controlActions();
    return uid == null ? list : list.filter(a => a.ueId === uid);
  });

  latestEvent = computed(() => this.filteredEvents()[0] ?? null);

  validSlaSamples = computed(() =>
    this.filteredEvents().filter(
      event => event.rawMetrics.throughputDlKbps != null
    ).length
  );

  slaCompliance = computed<number | null>(() => {
    const validSamples = this.filteredEvents().filter(
      event => event.rawMetrics.throughputDlKbps != null
    );

    if (validSamples.length === 0) return null;

    const compliant = validSamples.filter(
      event =>
        event.rawMetrics.throughputDlKbps! >=
        event.evaluation.slaThresholdDlKbps
    ).length;

    return (compliant / validSamples.length) * 100;
  });

  rcEfficacyStats = computed(() => {
    const all = this.filteredActions();
    const evaluated = all.filter(
      a => a.actionType === 'RC_STYLE1_QOS_FLOW_MAPPING' &&
        a.executionResult !== 'OBSERVING' &&
        a.executionResult !== 'PENDING'
    );
    const improved = evaluated.filter(a => this.getEfficacy(a) === 'IMPROVED').length;
    const excluded = all.length - evaluated.length;
    const rate = evaluated.length === 0 ? 0 : (improved / evaluated.length) * 100;
    return { rate, improved, evaluated: evaluated.length, excluded };
  });

  avgDlKbps = computed(() => {
    const validSamples = this.events()
      .map(event => event.rawMetrics.throughputDlKbps)
      .filter((value): value is number => value != null);

    if (validSamples.length === 0) return 0;

    const sum = validSamples.reduce(
      (acc, value) => acc + value,
      0
    );

    return sum / validSamples.length;
  });

  onSelectUe(ueId: number | null): void {
    this.selectedUeId.set(ueId);
    const baseUrl = environment.apiUrl;
    const rcBaseUrl = baseUrl.replace('/telemetry', '/control-actions');
    const query = ueId != null ? '?ueId=' + ueId : '';

    fetch(baseUrl + query)
      .then(res => res.json())
      .then((data: KpmTelemetryEventDto[]) => {
        if (ueId == null) {
          this.events.set(data);
        } else {
          this.events.update(curr => {
            const others = curr.filter(e => e.ueId !== ueId);
            return [...data, ...others].slice(0, 120);
          });
        }
      })
      .catch(() => { });

    fetch(rcBaseUrl + query)
      .then(res => res.json())
      .then((data: RicControlActionDto[]) => {
        if (ueId == null) {
          this.controlActions.set(data);
        } else {
          this.controlActions.update(curr => {
            const others = curr.filter(a => a.ueId !== ueId);
            return [...data, ...others].slice(0, 60);
          });
        }
      })
      .catch(() => { });
  }

  isWarning(diagnosis: DiagnosisCode): boolean {
    return (
      diagnosis === 'SLA_BREACH_UNKNOWN_CAUSE' ||
      diagnosis === 'INSUFFICIENT_DATA'
    );
  }

  isCritical(diagnosis: DiagnosisCode): boolean {
    return (
      diagnosis === 'CELL_CONGESTION' ||
      diagnosis === 'RF_INTERFERENCE'
    );
  }

  updatePolicyField<K extends keyof A1PolicyDto>(
    field: K,
    value: unknown
  ): void {
    let parsed: unknown = value;
    if (
      field === 'slaMinDlKbps' ||
      field === 'triggerSamples' ||
      field === 'verifySamples' ||
      field === 'cooldownMs'
    ) {
      const n = Number(value);
      if (!Number.isFinite(n) || n <= 0) {
        return;
      }
      parsed = n;
    }
    this.a1Policy.update(policy => ({
      ...policy,
      [field]: parsed as A1PolicyDto[K]
    }));
  }

  applyPreset(
    name: string,
    sla: number,
    trig: number,
    ver: number,
    cd: number,
    enabled: boolean
  ): void {
    this.a1Policy.update(policy => ({
      ...policy,
      policyName: name,
      slaMinDlKbps: sla,
      triggerSamples: trig,
      verifySamples: ver,
      cooldownMs: cd,
      controlEnabled: enabled
    }));

    this.savePolicy();
  }

  savePolicy(): void {
    const a1Url = environment.apiUrl.replace(
      '/telemetry',
      '/a1/policies/active'
    );

    this.isSavingPolicy.set(true);

    const cur = this.a1Policy();
    const cleanPayload = {
      policyId: cur.policyId || 'SLA_DL_MIN_POLICY_V1',
      policyName: cur.policyName || '5G SA eMBB Downlink SLA Policy',
      slaMinDlKbps: Number(cur.slaMinDlKbps) > 0 ? Number(cur.slaMinDlKbps) : 2000,
      triggerSamples: Number(cur.triggerSamples) > 0 ? Math.round(Number(cur.triggerSamples)) : 3,
      verifySamples: Number(cur.verifySamples) > 0 ? Math.round(Number(cur.verifySamples)) : 3,
      cooldownMs: Number(cur.cooldownMs) >= 1000 ? Math.round(Number(cur.cooldownMs)) : 15000,
      controlEnabled: Boolean(cur.controlEnabled),
      targetUeId: cur.targetUeId ?? null
    };

    fetch(a1Url, {
      method: 'PUT',
      headers: {
        'Content-Type': 'application/json'
      },
      body: JSON.stringify(cleanPayload)
    })
      .then(response => {
        if (!response.ok) {
          throw new Error(
            `Falha ao publicar política A1: HTTP ${response.status}`
          );
        }

        return response.json();
      })
      .then((saved: A1PolicyDto) => {
        this.a1Policy.set(saved);
      })
      .catch(error => {
        console.error('Erro na publicação A1:', error);
      })
      .finally(() => {
        this.isSavingPolicy.set(false);
      });
  }

  getEfficacy(act: RicControlActionDto): string {
    try {
      const after = act.afterMetricsJson
        ? JSON.parse(act.afterMetricsJson)
        : null;

      if (after && after.efficacy) {
        return after.efficacy;
      }

      if (
        act.executionResult === 'IMPROVED' ||
        act.executionResult === 'DEGRADED'
      ) {
        return act.executionResult;
      }

      if (act.executionResult === 'NO_EFFECT') {
        return 'UNCHANGED';
      }

      if (act.executionResult === 'ROLLED_BACK') {
        return 'REVERTED';
      }

      return 'PENDING';
    } catch {
      return 'PENDING';
    }
  }

  formatBeforeAfter(act: RicControlActionDto): string {
    try {
      const before = act.beforeMetricsJson
        ? JSON.parse(act.beforeMetricsJson)
        : null;

      const after = act.afterMetricsJson
        ? JSON.parse(act.afterMetricsJson)
        : null;

      const beforeStr =
        before && before.dl_kbps != null
          ? Number(before.dl_kbps).toFixed(2) + ' kbps'
          : '—';

      if (!after || after.dl_kbps == null) {
        return act.executionResult === 'ROLLED_BACK'
          ? beforeStr + ' → rollback solicitado'
          : beforeStr + ' → aguardando...';
      }

      const afterStr =
        Number(after.dl_kbps).toFixed(2) + ' kbps';

      const delta =
        after.delta_pct != null
          ? ' (' +
          (Number(after.delta_pct) >= 0 ? '+' : '') +
          Number(after.delta_pct).toFixed(1) +
          '%)'
          : '';

      return beforeStr + ' → ' + afterStr + delta;
    } catch {
      return '—';
    }
  }

  ngOnInit(): void {
    if (!isPlatformBrowser(this.platformId)) return;

    const baseUrl = environment.apiUrl;

    const rcBaseUrl = baseUrl.replace(
      '/telemetry',
      '/control-actions'
    );

    const a1BaseUrl = baseUrl.replace(
      '/telemetry',
      '/a1/policies'
    );

    fetch(a1BaseUrl + '/active')
      .then(response => {
        if (!response.ok) {
          throw new Error(`HTTP ${response.status}`);
        }

        return response.json();
      })
      .then((policy: A1PolicyDto) => {
        this.a1Policy.set(policy);
      })
      .catch(error => {
        console.error('Erro ao carregar política A1:', error);
      });

    this.a1EventSource = new EventSource(
      a1BaseUrl + '/stream'
    );

    this.a1EventSource.addEventListener(
      'a1-policy-event',
      (msg: MessageEvent) => {
        try {
          const incoming: A1PolicyDto = JSON.parse(msg.data);
          this.a1Policy.set(incoming);
        } catch (error) {
          console.error('Erro ao interpretar evento A1:', error);
        }
      }
    );

    fetch(baseUrl)
      .then(response => {
        if (!response.ok) {
          throw new Error(`HTTP ${response.status}`);
        }

        return response.json();
      })
      .then((data: KpmTelemetryEventDto[]) => {
        this.events.set(data.slice(0, 120));
      })
      .catch(error => {
        console.error('Erro ao carregar histórico KPM:', error);
      });

    this.kpmEventSource = new EventSource(
      baseUrl + '/stream'
    );

    this.kpmEventSource.onopen = () => {
      this.isConnected.set(true);
    };

    this.kpmEventSource.onerror = () => {
      this.isConnected.set(false);
    };

    this.kpmEventSource.addEventListener(
      'kpm-event',
      (msg: MessageEvent) => {
        try {
          const incoming: KpmTelemetryEventDto = JSON.parse(msg.data);

          this.events.update(current => {
            const updated = [
              incoming,
              ...current.filter(
                event => event.eventId !== incoming.eventId
              )
            ];

            return updated.slice(0, 120);
          });
        } catch (error) {
          console.error('Erro ao interpretar evento KPM:', error);
        }
      }
    );

    fetch(rcBaseUrl)
      .then(response => {
        if (!response.ok) {
          throw new Error(`HTTP ${response.status}`);
        }

        return response.json();
      })
      .then((data: RicControlActionDto[]) => {
        this.controlActions.set(data.slice(0, 60));
      })
      .catch(error => {
        console.error('Erro ao carregar histórico RC:', error);
      });

    this.rcEventSource = new EventSource(
      rcBaseUrl + '/stream'
    );

    this.rcEventSource.addEventListener(
      'rc-action-event',
      (msg: MessageEvent) => {
        try {
          const incoming: RicControlActionDto = JSON.parse(msg.data);

          this.controlActions.update(current => {
            const idx = current.findIndex(
              action => action.actionId === incoming.actionId
            );

            if (idx >= 0) {
              const copy = [...current];
              copy[idx] = incoming;
              return copy;
            }

            return [incoming, ...current].slice(0, 60);
          });
        } catch (error) {
          console.error('Erro ao interpretar evento RC:', error);
        }
      }
    );
  }

  ngOnDestroy(): void {
    this.kpmEventSource?.close();
    this.rcEventSource?.close();
    this.a1EventSource?.close();
  }
}
