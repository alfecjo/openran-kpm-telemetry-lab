#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace xapp {

struct UeKpmSnapshot {
  std::string schema_version = "1.0";
  std::string event_id;
  std::string source_node_id;
  int64_t measurement_timestamp_ms = 0;
  int64_t e2_latency_us = 0;
  uint64_t ue_id = 0;
  std::optional<double> throughput_dl_kbps;
  std::optional<double> throughput_ul_kbps;
  std::optional<double> prb_dl_used;
  std::optional<double> prb_dl_available;
  std::optional<double> prb_ul_used;
  std::optional<double> prb_ul_available;
  std::optional<double> sinr_db;
  std::optional<double> cqi;
  std::optional<double> bler_dl;
  std::optional<double> rlc_packet_drop_rate_dl;
  std::optional<double> rlc_sdu_delay_dl_ms;
  std::optional<double> packet_success_rate_ul;
  std::optional<double> prb_dl_usage_pct;
  std::optional<double> prb_ul_usage_pct;
  double sla_threshold_dl_kbps = 6.00;
  std::string diagnosis = "INSUFFICIENT_DATA";
  std::string evidence;
};

std::string serialize_snapshot_v1(const UeKpmSnapshot &s);
void compute_derived_and_diagnosis(UeKpmSnapshot &snap);

} // namespace xapp
