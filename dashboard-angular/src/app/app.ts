import { Component, OnInit, OnDestroy, signal, computed, inject, PLATFORM_ID } from '@angular/core';
import { CommonModule, isPlatformBrowser } from '@angular/common';

export interface KpmTelemetryEvent {
  timestampMs: number;
  ueId: number;
  throughputDlKbps: number;
  throughputUlKbps: number;
  e2LatencyUs: number;
  slaThresholdKbps: number;
  status: 'HEALTHY' | 'DEGRADED';
  recommendation: string;
}

@Component({
  selector: 'app-root',
  standalone: true,
  imports: [CommonModule],
  template: `
    <div class="dashboard-container">
      <header class="topbar">
        <div>
          <h1>Open RAN Near-RT RIC — E2SM-KPM Telemetry</h1>
          <p class="subtitle">Monitoramento de Enlace 5G / FWA & Detecção de SLA em Tempo Real (ARM64)</p>
        </div>
        <div class="connection-badge" [class.connected]="isConnected()">
          <span class="dot"></span>
          {{ isConnected() ? 'SSE Stream Ativo (Spring Boot 21)' : 'Conectando ao RIC...' }}
        </div>
      </header>

      @if (latestEvent(); as current) {
        <section class="kpi-grid">
          <div class="kpi-card" [class.degraded]="current.status === 'DEGRADED'">
            <span class="kpi-label">Status do Enlace (UE {{ current.ueId }})</span>
            <strong class="kpi-value">{{ current.status }}</strong>
            <span class="kpi-foot">Limiar SLA: {{ current.slaThresholdKbps }} kbps</span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Throughput Download (DRB.UEThpDl)</span>
            <strong class="kpi-value">{{ current.throughputDlKbps | number:'1.2-2' }} <small>kbps</small></strong>
            <span class="kpi-foot">Média Móvel: {{ avgDlKbps() | number:'1.2-2' }} kbps</span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Throughput Upload (DRB.UEThpUl)</span>
            <strong class="kpi-value">{{ current.throughputUlKbps | number:'1.2-2' }} <small>kbps</small></strong>
            <span class="kpi-foot">Canal Uplink E2SM-KPM</span>
          </div>

          <div class="kpi-card">
            <span class="kpi-label">Conformidade SLA (Janela {{ events().length }})</span>
            <strong class="kpi-value">{{ slaCompliance() | number:'1.0-1' }}%</strong>
            <span class="kpi-foot">{{ degradedCount() }} alertas de degradação</span>
          </div>
        </section>

        <section class="alert-banner" [class.alert-danger]="current.status === 'DEGRADED'">
          <strong>Diagnóstico xApp C++:</strong> {{ current.recommendation }}
        </section>
      } @else {
        <div class="empty-state">
          Aguardando pacotes E2SM-KPM do Near-RT RIC... Verifique se o xApp C++ e o Spring Boot estão ativos.
        </div>
      }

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
                <th>SLA (kbps)</th>
                <th>Status</th>
                <th>Recomendação</th>
              </tr>
            </thead>
            <tbody>
              @for (item of events(); track item.timestampMs + '-' + $index) {
                <tr [class.row-degraded]="item.status === 'DEGRADED'">
                  <td>{{ item.timestampMs | date:'HH:mm:ss.SSS' }}</td>
                  <td>{{ item.ueId }}</td>
                  <td><strong>{{ item.throughputDlKbps | number:'1.2-2' }}</strong></td>
                  <td>{{ item.throughputUlKbps | number:'1.2-2' }}</td>
                  <td>{{ item.slaThresholdKbps | number:'1.2-2' }}</td>
                  <td>
                    <span class="pill" [class.pill-danger]="item.status === 'DEGRADED'">
                      {{ item.status }}
                    </span>
                  </td>
                  <td>{{ item.recommendation }}</td>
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
    .dashboard-container { max-width: 1200px; margin: 0 auto; padding: 24px; }
    .topbar { display: flex; justify-content: space-between; align-items: center; border-bottom: 1px solid #1e293b; padding-bottom: 16px; margin-bottom: 24px; flex-wrap: wrap; gap: 12px; }
    h1 { margin: 0; font-size: 1.5rem; color: #38bdf8; }
    .subtitle { margin: 4px 0 0; color: #94a3b8; font-size: 0.9rem; }
    .connection-badge { display: flex; align-items: center; gap: 8px; background: #1e293b; padding: 8px 14px; border-radius: 999px; font-size: 0.85rem; color: #94a3b8; }
    .connection-badge.connected { color: #4ade80; border: 1px solid rgba(74, 222, 128, 0.3); }
    .dot { width: 8px; height: 8px; border-radius: 50%; background: #64748b; }
    .connected .dot { background: #4ade80; box-shadow: 0 0 8px #4ade80; }
    .kpi-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(230px, 1fr)); gap: 16px; margin-bottom: 20px; }
    .kpi-card { background: #1e293b; border: 1px solid #334155; border-radius: 12px; padding: 18px; display: flex; flex-direction: column; gap: 6px; }
    .kpi-card.degraded { border-color: #ef4444; background: rgba(127, 29, 29, 0.25); }
    .kpi-label { font-size: 0.8rem; color: #94a3b8; text-transform: uppercase; letter-spacing: 0.04em; }
    .kpi-value { font-size: 1.8rem; color: #f8fafc; }
    .kpi-card.degraded .kpi-value { color: #f87171; }
    .kpi-foot { font-size: 0.8rem; color: #64748b; }
    .alert-banner { background: rgba(16, 185, 129, 0.15); border-left: 4px solid #10b981; padding: 14px 18px; border-radius: 8px; margin-bottom: 24px; font-size: 0.95rem; }
    .alert-banner.alert-danger { background: rgba(239, 68, 68, 0.15); border-left-color: #ef4444; color: #fecaca; }
    .history-section h2 { font-size: 1.1rem; margin-bottom: 12px; color: #cbd5e1; }
    .table-wrapper { overflow-x: auto; background: #1e293b; border-radius: 12px; border: 1px solid #334155; }
    table { width: 100%; border-collapse: collapse; text-align: left; font-size: 0.9rem; }
    th, td { padding: 12px 16px; border-bottom: 1px solid #334155; }
    th { background: #0f172a; color: #94a3b8; font-weight: 600; }
    .row-degraded { background: rgba(239, 68, 68, 0.08); }
    .pill { padding: 3px 10px; border-radius: 999px; font-size: 0.75rem; font-weight: 600; background: rgba(16, 185, 129, 0.2); color: #34d399; }
    .pill-danger { background: rgba(239, 68, 68, 0.25); color: #f87171; }
    .empty-state { text-align: center; padding: 48px; background: #1e293b; border-radius: 12px; color: #94a3b8; margin-bottom: 24px; }
  `]
})
export class App implements OnInit, OnDestroy {
  private platformId = inject(PLATFORM_ID);
  private eventSource?: EventSource;

  events = signal<KpmTelemetryEvent[]>([]);
  isConnected = signal<boolean>(false);

  latestEvent = computed(() => this.events()[0] ?? null);
  degradedCount = computed(() => this.events().filter(e => e.status === 'DEGRADED').length);
  slaCompliance = computed(() => {
    const list = this.events();
    if (list.length === 0) return 100;
    const healthy = list.length - this.degradedCount();
    return (healthy / list.length) * 100;
  });
  avgDlKbps = computed(() => {
    const list = this.events();
    if (list.length === 0) return 0;
    const sum = list.reduce((acc, item) => acc + item.throughputDlKbps, 0);
    return sum / list.length;
  });

  ngOnInit(): void {
    if (!isPlatformBrowser(this.platformId)) return;

    const apiHost = window.location.hostname;
    const baseUrl = `http://${apiHost}:8080/api/v1/telemetry`;

    fetch(baseUrl)
      .then(res => res.json())
      .then((data: KpmTelemetryEvent[]) => this.events.set(data))
      .catch(() => { });

    this.eventSource = new EventSource(`${baseUrl}/stream`);
    this.eventSource.onopen = () => this.isConnected.set(true);
    this.eventSource.onerror = () => this.isConnected.set(false);
    this.eventSource.addEventListener('kpm-event', (msg: MessageEvent) => {
      const incoming: KpmTelemetryEvent = JSON.parse(msg.data);
      this.events.update(current => [incoming, ...current].slice(0, 50));
    });
  }

  ngOnDestroy(): void {
    this.eventSource?.close();
  }
}
