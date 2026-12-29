#include "kpm_telemetry.hpp"

#include "cell_state.hpp"
#include "json_utils.hpp"

#include <algorithm>
#include <atomic>
#include <iomanip>
#include <sstream>

namespace xapp {

std::string serialize_snapshot_v1(const UeKpmSnapshot &s) {
  const std::string Q(1, 34);
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(2) << "{" << Q << "schemaVersion" << Q
      << ":" << Q << s.schema_version << Q << "," << Q << "eventId" << Q << ":"
      << Q << escape_json(s.event_id) << Q << "," << Q << "sourceNodeId" << Q
      << ":" << Q << escape_json(s.source_node_id) << Q << "," << Q
      << "measurementTimestampMs" << Q << ":" << s.measurement_timestamp_ms
      << "," << Q << "e2IndicationLatencyUs" << Q << ":" << s.e2_latency_us
      << "," << Q << "ueId" << Q << ":" << s.ue_id << "," << Q << "rawMetrics"
      << Q << ":{" << Q << "throughputDlKbps" << Q << ":"
      << opt_to_json(s.throughput_dl_kbps) << "," << Q << "throughputUlKbps"
      << Q << ":" << opt_to_json(s.throughput_ul_kbps) << "," << Q
      << "prbDlUsed" << Q << ":" << opt_to_json(s.prb_dl_used) << "," << Q
      << "prbDlAvailable" << Q << ":" << opt_to_json(s.prb_dl_available) << ","
      << Q << "prbUlUsed" << Q << ":" << opt_to_json(s.prb_ul_used) << "," << Q
      << "prbUlAvailable" << Q << ":" << opt_to_json(s.prb_ul_available) << ","
      << Q << "sinrDb" << Q << ":" << opt_to_json(s.sinr_db) << "," << Q
      << "cqi" << Q << ":" << opt_to_json(s.cqi) << "," << Q << "blerDl" << Q
      << ":" << opt_to_json(s.bler_dl) << "," << Q << "rlcPacketDropRateDl" << Q
      << ":" << opt_to_json(s.rlc_packet_drop_rate_dl) << "," << Q
      << "packetSuccessRateUl" << Q << ":"
      << opt_to_json(s.packet_success_rate_ul) << "}," << Q << "derivedMetrics"
      << Q << ":{" << Q << "prbDlUsagePct" << Q << ":"
      << opt_to_json(s.prb_dl_usage_pct) << "," << Q << "prbUlUsagePct" << Q
      << ":" << opt_to_json(s.prb_ul_usage_pct) << "}," << Q << "evaluation"
      << Q << ":{" << Q << "slaThresholdDlKbps" << Q << ":"
      << s.sla_threshold_dl_kbps << "," << Q << "diagnosis" << Q << ":" << Q
      << s.diagnosis << Q << "," << Q << "evidence" << Q << ":" << Q
      << escape_json(s.evidence) << Q << "}" << "}";
  return oss.str();
}

void compute_derived_and_diagnosis(UeKpmSnapshot &snap) {
  if (!snap.prb_dl_used.has_value() &&
      g_cell_prb_dl_used.load(std::memory_order_relaxed) >= 0.0) {
    snap.prb_dl_used = g_cell_prb_dl_used.load(std::memory_order_relaxed);
  }
  if (!snap.prb_dl_available.has_value() &&
      g_cell_prb_dl_avail.load(std::memory_order_relaxed) > 0.0) {
    snap.prb_dl_available = g_cell_prb_dl_avail.load(std::memory_order_relaxed);
  }
  if (!snap.prb_dl_usage_pct.has_value() &&
      g_cell_prb_dl_pct.load(std::memory_order_relaxed) >= 0.0) {
    snap.prb_dl_usage_pct = g_cell_prb_dl_pct.load(std::memory_order_relaxed);
  }
  if (snap.prb_dl_used.has_value() && snap.prb_dl_available.has_value() &&
      snap.prb_dl_available.value() > 0.0) {
    double raw_pct =
        (snap.prb_dl_used.value() / snap.prb_dl_available.value()) * 100.0;
    snap.prb_dl_usage_pct = std::min(100.0, std::max(0.0, raw_pct));
  }
  if (snap.prb_ul_used.has_value() && snap.prb_ul_available.has_value() &&
      snap.prb_ul_available.value() > 0.0) {
    snap.prb_ul_usage_pct =
        (snap.prb_ul_used.value() / snap.prb_ul_available.value()) * 100.0;
  }
  if (!snap.throughput_dl_kbps.has_value()) {
    snap.diagnosis = "INSUFFICIENT_DATA";
    snap.evidence = "Metrica DRB.UEThpDl ausente na indicacao KPM.";
    return;
  }
  double dl = snap.throughput_dl_kbps.value();
  std::ostringstream ev;
  ev << std::fixed << std::setprecision(2);
  if (dl >= snap.sla_threshold_dl_kbps) {
    snap.diagnosis = "NORMAL";
    ev << "DL=" << dl << " kbps >= SLA (" << snap.sla_threshold_dl_kbps
       << " kbps).";
    snap.evidence = ev.str();
    return;
  }
  bool has_high_prb = snap.prb_dl_usage_pct.has_value() &&
                      snap.prb_dl_usage_pct.value() >= 80.0;
  bool has_bad_rf = (snap.rlc_packet_drop_rate_dl.has_value() &&
                     snap.rlc_packet_drop_rate_dl.value() > 1.0) ||
                    (snap.rlc_sdu_delay_dl_ms.has_value() &&
                     snap.rlc_sdu_delay_dl_ms.value() > 50.0) ||
                    (snap.sinr_db.has_value() && snap.sinr_db.value() < 5.0) ||
                    (snap.cqi.has_value() && snap.cqi.value() <= 5.0) ||
                    (snap.bler_dl.has_value() && snap.bler_dl.value() > 10.0);
  if (has_high_prb) {
    snap.diagnosis = "CELL_CONGESTION";
    ev << "DL=" << dl << " < SLA e PRB_DL=" << snap.prb_dl_usage_pct.value()
       << "% (>=80%).";
  } else if (has_bad_rf) {
    snap.diagnosis = "RLC_DROP_OR_DELAY_DEGRADATION";
    ev << "DL=" << dl << " < SLA com perda/atraso RLC elevado (Drop="
       << snap.rlc_packet_drop_rate_dl.value_or(0.0)
       << "%, Delay=" << snap.rlc_sdu_delay_dl_ms.value_or(0.0) << "ms).";
  } else if (snap.prb_dl_usage_pct.has_value() &&
             snap.prb_dl_usage_pct.value() < 20.0) {
    snap.diagnosis = "LOW_TRAFFIC_DEMAND";
    ev << "DL=" << dl << " < SLA (" << snap.sla_threshold_dl_kbps
       << " kbps), mas PRB_DL=" << snap.prb_dl_usage_pct.value()
       << "% (fonte de trafego ociosa/baixa demanda).";
  } else {
    snap.diagnosis = "SLA_BREACH_PARTIAL_LOAD";
    ev << "SLA_BREACH: DL=" << dl << " < SLA (" << snap.sla_threshold_dl_kbps
       << " kbps) com PRB_DL=" << snap.prb_dl_usage_pct.value_or(-1.0) << "%.";
  }
  snap.evidence = ev.str();
}

} // namespace xapp
