#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <deque>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>

extern "C" {
#include "e42_xapp_api.h"
#include "time_now_us.h"
}

namespace {

// ============================================================================
// 1. CONFIGURAÇÃO DINÂMICA VIA VARIÁVEIS DE AMBIENTE (.env)
// ============================================================================

std::string get_env_str(const char *key, const std::string &fallback) {
  const char *val = std::getenv(key);
  return (val && *val) ? std::string(val) : fallback;
}

double get_env_double(const char *key, double fallback) {
  const char *val = std::getenv(key);
  if (!val || !*val)
    return fallback;
  try {
    return std::stod(val);
  } catch (...) {
    return fallback;
  }
}

uint64_t get_env_uint64(const char *key, uint64_t fallback) {
  const char *val = std::getenv(key);
  if (!val || !*val)
    return fallback;
  try {
    return std::stoull(val);
  } catch (...) {
    return fallback;
  }
}

struct XappConfig {
  std::string backend_url =
      get_env_str("XAPP_BACKEND_URL", "http://localhost:8080/api/v1/telemetry");
  std::string source_node_id =
      get_env_str("XAPP_SOURCE_NODE_ID", "flexric-e2-node");
  uint32_t report_period_ms =
      static_cast<uint32_t>(get_env_uint64("XAPP_REPORT_PERIOD_MS", 1000));
  double sla_min_dl_kbps = get_env_double("XAPP_SLA_MIN_DL_KBPS", 6.00);
  size_t queue_max_size =
      static_cast<size_t>(get_env_uint64("XAPP_QUEUE_MAX_SIZE", 1000));
};

XappConfig g_cfg;

// ============================================================================
// 2. ESTRUTURA DE DADOS — CONTRATO JSON V1.0
// ============================================================================

struct UeKpmSnapshot {
  std::string schema_version = "1.0";
  std::string event_id;
  std::string source_node_id;
  int64_t measurement_timestamp_ms = 0;
  int64_t e2_latency_us = 0;
  uint64_t ue_id = 0;

  // Métricas Brutas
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
  std::optional<double> packet_success_rate_ul;

  // Métricas Derivadas
  std::optional<double> prb_dl_usage_pct;
  std::optional<double> prb_ul_usage_pct;

  // Avaliação & Diagnóstico
  double sla_threshold_dl_kbps = 6.00;
  std::string diagnosis = "INSUFFICIENT_DATA";
  std::string evidence;
};

// ============================================================================
// 3. FILA LIMITADA ASSÍNCRONA (DESACOPLA CALLBACK E2 DO HTTP)
// ============================================================================

class BoundedTelemetryQueue {
public:
  void init(size_t max_capacity) {
    std::lock_guard<std::mutex> lock(mtx_);
    max_capacity_ = max_capacity > 0 ? max_capacity : 1000;
    stop_ = false;
  }

  void push(UeKpmSnapshot &&item) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (queue_.size() >= max_capacity_) {
      queue_.pop_front();
      dropped_count_.fetch_add(1, std::memory_order_relaxed);
    }
    queue_.push_back(std::move(item));
    cv_.notify_one();
  }

  bool pop(UeKpmSnapshot &out) {
    std::unique_lock<std::mutex> lock(mtx_);
    cv_.wait(lock, [this] { return !queue_.empty() || stop_; });
    if (stop_ && queue_.empty()) {
      return false;
    }
    out = std::move(queue_.front());
    queue_.pop_front();
    return true;
  }

  void shutdown() {
    std::lock_guard<std::mutex> lock(mtx_);
    stop_ = true;
    cv_.notify_all();
  }

  uint64_t dropped_count() const {
    return dropped_count_.load(std::memory_order_relaxed);
  }

private:
  size_t max_capacity_{1000};
  std::deque<UeKpmSnapshot> queue_;
  mutable std::mutex mtx_;
  std::condition_variable cv_;
  bool stop_{false};
  std::atomic<uint64_t> dropped_count_{0};
};

BoundedTelemetryQueue g_telemetry_queue;
std::thread g_worker_thread;
std::atomic<uint64_t> g_event_seq{0};

// ============================================================================
// 4. SERIALIZAÇÃO JSON V1.0 & WORKER HTTP PERSISTENTE
// ============================================================================

std::string opt_to_json(const std::optional<double> &val) {
  if (!val.has_value() || std::isnan(val.value()) || std::isinf(val.value())) {
    return "null";
  }
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(2) << val.value();
  return oss.str();
}

std::string escape_json(const std::string &s) {
  std::ostringstream oss;
  for (char c : s) {
    switch (c) {
    case '"':
      oss << "\\\"";
      break;
    case '\\':
      oss << "\\\\";
      break;
    case '\n':
      oss << "\\n";
      break;
    case '\r':
      oss << "\\r";
      break;
    default:
      oss << c;
      break;
    }
  }
  return oss.str();
}

std::string serialize_snapshot_v1(const UeKpmSnapshot &s) {
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(2) << "{" << "\"schemaVersion\":\""
      << s.schema_version << "\"," << "\"eventId\":\""
      << escape_json(s.event_id) << "\"," << "\"sourceNodeId\":\""
      << escape_json(s.source_node_id) << "\","
      << "\"measurementTimestampMs\":" << s.measurement_timestamp_ms << ","
      << "\"e2IndicationLatencyUs\":" << s.e2_latency_us << ","
      << "\"ueId\":" << s.ue_id << "," << "\"rawMetrics\":{"
      << "\"throughputDlKbps\":" << opt_to_json(s.throughput_dl_kbps) << ","
      << "\"throughputUlKbps\":" << opt_to_json(s.throughput_ul_kbps) << ","
      << "\"prbDlUsed\":" << opt_to_json(s.prb_dl_used) << ","
      << "\"prbDlAvailable\":" << opt_to_json(s.prb_dl_available) << ","
      << "\"prbUlUsed\":" << opt_to_json(s.prb_ul_used) << ","
      << "\"prbUlAvailable\":" << opt_to_json(s.prb_ul_available) << ","
      << "\"sinrDb\":" << opt_to_json(s.sinr_db) << ","
      << "\"cqi\":" << opt_to_json(s.cqi) << ","
      << "\"blerDl\":" << opt_to_json(s.bler_dl) << ","
      << "\"rlcPacketDropRateDl\":" << opt_to_json(s.rlc_packet_drop_rate_dl)
      << ","
      << "\"packetSuccessRateUl\":" << opt_to_json(s.packet_success_rate_ul)
      << "}," << "\"derivedMetrics\":{"
      << "\"prbDlUsagePct\":" << opt_to_json(s.prb_dl_usage_pct) << ","
      << "\"prbUlUsagePct\":" << opt_to_json(s.prb_ul_usage_pct) << "},"
      << "\"evaluation\":{"
      << "\"slaThresholdDlKbps\":" << s.sla_threshold_dl_kbps << ","
      << "\"diagnosis\":\"" << s.diagnosis << "\"," << "\"evidence\":\""
      << escape_json(s.evidence) << "\"" << "}" << "}";
  return oss.str();
}

void telemetry_http_worker() {
  CURL *curl = curl_easy_init();
  struct curl_slist *headers = nullptr;

  if (curl) {
    headers = curl_slist_append(headers, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, g_cfg.backend_url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 500L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 250L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
  }

  UeKpmSnapshot snap;
  while (g_telemetry_queue.pop(snap)) {
    std::cout << "[xApp-KPM] UE=" << snap.ue_id
              << " | DL=" << opt_to_json(snap.throughput_dl_kbps) << " kbps"
              << " | UL=" << opt_to_json(snap.throughput_ul_kbps) << " kbps"
              << " | Diag=[" << snap.diagnosis << "]";

    if (!curl) {
      std::cout << " -> [HTTP] CURL indisponivel\n";
      continue;
    }

    std::string payload = serialize_snapshot_v1(snap);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                     static_cast<long>(payload.size()));

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
      std::cout << " -> [HTTP] Offline (" << curl_easy_strerror(res)
                << ") | Dropped=" << g_telemetry_queue.dropped_count() << "\n";
    } else {
      long http_code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
      std::cout << " -> [HTTP] " << http_code << "\n";
    }
  }

  if (headers)
    curl_slist_free_all(headers);
  if (curl)
    curl_easy_cleanup(curl);
}

// ============================================================================
// 5. DIAGNÓSTICO MULTI-MÉTRICA & CÁLCULO DERIVADO
// ============================================================================

void compute_derived_and_diagnosis(UeKpmSnapshot &snap) {
  if (snap.prb_dl_used.has_value() && snap.prb_dl_available.has_value() &&
      snap.prb_dl_available.value() > 0.0) {
    snap.prb_dl_usage_pct =
        (snap.prb_dl_used.value() / snap.prb_dl_available.value()) * 100.0;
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
  bool has_bad_rf = (snap.sinr_db.has_value() && snap.sinr_db.value() < 5.0) ||
                    (snap.cqi.has_value() && snap.cqi.value() <= 5.0) ||
                    (snap.bler_dl.has_value() && snap.bler_dl.value() > 10.0);
  if (has_high_prb) {
    snap.diagnosis = "CELL_CONGESTION";
    ev << "DL=" << dl << " < SLA e PRB_DL=" << snap.prb_dl_usage_pct.value()
       << "% (>=80%).";
  } else if (has_bad_rf) {
    snap.diagnosis = "RF_INTERFERENCE";
    ev << "DL=" << dl << " < SLA com degradacao RF (SINR="
       << (snap.sinr_db ? std::to_string(*snap.sinr_db) : "N/A")
       << ", CQI=" << (snap.cqi ? std::to_string(*snap.cqi) : "N/A") << ").";
  } else if (!snap.prb_dl_usage_pct.has_value() && !snap.sinr_db.has_value() &&
             !snap.cqi.has_value()) {
    snap.diagnosis = "INSUFFICIENT_DATA";
    ev << "DL=" << dl << " < SLA (" << snap.sla_threshold_dl_kbps
       << " kbps), mas PRB e metricas RF estao indisponiveis no E2 Node.";
  } else {
    snap.diagnosis = "INSUFFICIENT_DATA";
    ev << "DL=" << dl << " < SLA sem saturacao de PRB ou falha RF conclusiva.";
  }
  snap.evidence = ev.str();
}
// ============================================================================
// 6. PARSER KPM & CALLBACK NEAR-RT (ZERO BLOQUEIO)
// ============================================================================
void parse_kpm_format_1(const kpm_ind_msg_format_1_t *msg_frm_1,
                        UeKpmSnapshot &snap) {
  for (size_t j = 0; j < msg_frm_1->meas_data_lst_len; j++) {
    const meas_data_lst_t &data_item = msg_frm_1->meas_data_lst[j];
    size_t record_idx = 0;
    for (size_t i = 0; i < msg_frm_1->meas_info_lst_len; i++) {
      const meas_info_format_1_lst_t &info_item = msg_frm_1->meas_info_lst[i];
      if (info_item.meas_type.type != meas_type_t::NAME_MEAS_TYPE) {
        record_idx += info_item.label_info_lst_len;
        continue;
      }
      std::string meas_name(
          reinterpret_cast<const char *>(info_item.meas_type.name.buf),
          info_item.meas_type.name.len);
      for (size_t z = 0; z < info_item.label_info_lst_len; z++) {
        if (record_idx >= data_item.meas_record_len)
          break;
        const meas_record_lst_t &rec = data_item.meas_record_lst[record_idx++];
        double val = (rec.value == REAL_MEAS_VALUE) ? rec.real_val
                     : (rec.value == INTEGER_MEAS_VALUE)
                         ? static_cast<double>(rec.int_val)
                         : 0.0;
        if (meas_name == "DRB.UEThpDl") {
          snap.throughput_dl_kbps = val;
        } else if (meas_name == "DRB.UEThpUl") {
          snap.throughput_ul_kbps = val;
        } else if (meas_name == "RRU.PrbTotDl" ||
                   meas_name == "RRU.PrbUsedDl") {
          snap.prb_dl_used = val;
        } else if (meas_name == "RRU.PrbAvailDl") {
          snap.prb_dl_available = val;
        } else if (meas_name == "RRU.PrbTotUl" ||
                   meas_name == "RRU.PrbUsedUl") {
          snap.prb_ul_used = val;
        } else if (meas_name == "RRU.PrbAvailUl") {
          snap.prb_ul_available = val;
        } else if (meas_name == "L1M.UL-SINR" || meas_name == "SINR") {
          snap.sinr_db = val;
        } else if (meas_name == "CQI" || meas_name == "DRB.CQI") {
          snap.cqi = val;
        } else if (meas_name == "BLER" || meas_name == "DRB.BlerDl") {
          snap.bler_dl = val;
        } else if (meas_name == "DRB.RlcPacketDropRateDl") {
          snap.rlc_packet_drop_rate_dl = val;
        } else if (meas_name == "DRB.PacketSuccessRateUlgNBUu") {
          snap.packet_success_rate_ul = val;
        }
      }
    }
  }
}
void finalize_and_enqueue(UeKpmSnapshot &snap, int64_t arrival_ms,
                          int64_t latency_us) {
  if (!snap.throughput_dl_kbps.has_value() &&
      !snap.throughput_ul_kbps.has_value()) {
    return;
  }
  uint64_t seq = g_event_seq.fetch_add(1, std::memory_order_relaxed);
  snap.source_node_id = g_cfg.source_node_id;
  snap.measurement_timestamp_ms = arrival_ms;
  snap.e2_latency_us = latency_us;
  snap.sla_threshold_dl_kbps = g_cfg.sla_min_dl_kbps;
  snap.event_id = snap.source_node_id + "-ue" + std::to_string(snap.ue_id) +
                  "-" + std::to_string(arrival_ms) + "-" + std::to_string(seq);
  compute_derived_and_diagnosis(snap);
  g_telemetry_queue.push(std::move(snap));
}
void sm_cb_kpm(sm_ag_if_rd_t const *rd) {
  if (!rd || rd->type != INDICATION_MSG_AGENT_IF_ANS_V0 ||
      rd->ind.type != KPM_STATS_V3_0) {
    return;
  }
  auto now_tp = std::chrono::system_clock::now();
  int64_t arrival_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           now_tp.time_since_epoch())
                           .count();
  int64_t now_us = time_now_us();
  const kpm_ind_data_t *ind = &rd->ind.kpm.ind;
  int64_t raw_start = ind->hdr.kpm_ric_ind_hdr_format_1.collectStartTime;
  int64_t latency_us = (raw_start > 1000000000000LL && now_us >= raw_start)
                           ? (now_us - raw_start)
                           : 0;
  if (ind->msg.type == FORMAT_1_INDICATION_MESSAGE) {
    UeKpmSnapshot snap{};
    parse_kpm_format_1(&ind->msg.frm_1, snap);
    finalize_and_enqueue(snap, arrival_ms, latency_us);
  } else if (ind->msg.type == FORMAT_3_INDICATION_MESSAGE) {
    const kpm_ind_msg_format_3_t *msg = &ind->msg.frm_3;
    for (size_t i = 0; i < msg->ue_meas_report_lst_len; i++) {
      UeKpmSnapshot snap{};
      const ue_id_e2sm_t &ue = msg->meas_report_per_ue[i].ue_meas_report_lst;
      if (ue.type == GNB_UE_ID_E2SM) {
        snap.ue_id = ue.gnb.amf_ue_ngap_id;
      }
      parse_kpm_format_1(&msg->meas_report_per_ue[i].ind_msg_format_1, snap);
      finalize_and_enqueue(snap, arrival_ms, latency_us);
    }
  }
}
kpm_act_def_format_1_t
fill_act_def_frm_1(const ric_report_style_item_t *report_item) {
  kpm_act_def_format_1_t ad_frm_1{};
  size_t sz = report_item->meas_info_for_action_lst_len;
  ad_frm_1.meas_info_lst_len = sz;
  ad_frm_1.meas_info_lst = static_cast<meas_info_format_1_lst_t *>(
      calloc(sz, sizeof(meas_info_format_1_lst_t)));
  for (size_t i = 0; i < sz; i++) {
    auto *item = &ad_frm_1.meas_info_lst[i];
    item->meas_type.type = meas_type_t::NAME_MEAS_TYPE;
    item->meas_type.name =
        copy_byte_array(report_item->meas_info_for_action_lst[i].name);
    item->label_info_lst_len = 1;
    item->label_info_lst =
        static_cast<label_info_lst_t *>(calloc(1, sizeof(label_info_lst_t)));
    item->label_info_lst[0].noLabel =
        static_cast<enum_value_e *>(calloc(1, sizeof(enum_value_e)));
    *item->label_info_lst[0].noLabel = TRUE_ENUM_VALUE;
  }
  ad_frm_1.gran_period_ms = g_cfg.report_period_ms;
  return ad_frm_1;
}
kpm_sub_data_t
build_kpm_subscription(const ric_report_style_item_t *report_item) {
  kpm_sub_data_t kpm_sub{};
  kpm_sub.ev_trg_def.type = FORMAT_1_RIC_EVENT_TRIGGER;
  kpm_sub.ev_trg_def.kpm_ric_event_trigger_format_1.report_period_ms =
      g_cfg.report_period_ms;
  kpm_sub.sz_ad = 1;
  kpm_sub.ad = static_cast<kpm_act_def_t *>(calloc(1, sizeof(kpm_act_def_t)));
  if (report_item->report_style_type == STYLE_1_RIC_SERVICE_REPORT) {
    kpm_sub.ad->type = FORMAT_1_ACTION_DEFINITION;
    kpm_sub.ad->frm_1 = fill_act_def_frm_1(report_item);
  } else if (report_item->report_style_type == STYLE_4_RIC_SERVICE_REPORT) {
    kpm_sub.ad->type = FORMAT_4_ACTION_DEFINITION;
    kpm_sub.ad->frm_4.matching_cond_lst_len = 1;
    kpm_sub.ad->frm_4.matching_cond_lst =
        static_cast<matching_condition_format_4_lst_t *>(
            calloc(1, sizeof(matching_condition_format_4_lst_t)));
    auto &test_info = kpm_sub.ad->frm_4.matching_cond_lst[0].test_info_lst;
    test_info.test_cond_type = S_NSSAI_TEST_COND_TYPE;
    test_info.S_NSSAI = TRUE_TEST_COND_TYPE;
    test_info.test_cond =
        static_cast<test_cond_e *>(calloc(1, sizeof(test_cond_e)));
    *test_info.test_cond = EQUAL_TEST_COND;
    test_info.test_cond_value =
        static_cast<test_cond_value_t *>(calloc(1, sizeof(test_cond_value_t)));
    test_info.test_cond_value->type = OCTET_STRING_TEST_COND_VALUE;
    test_info.test_cond_value->octet_string_value =
        static_cast<byte_array_t *>(calloc(1, sizeof(byte_array_t)));
    test_info.test_cond_value->octet_string_value->len = 1;
    test_info.test_cond_value->octet_string_value->buf =
        static_cast<uint8_t *>(calloc(1, sizeof(uint8_t)));
    test_info.test_cond_value->octet_string_value->buf[0] = 1;
    kpm_sub.ad->frm_4.action_def_format_1 = fill_act_def_frm_1(report_item);
  }
  return kpm_sub;
}
} // namespace
int main(int argc, char *argv[]) {
  curl_global_init(CURL_GLOBAL_ALL);
  g_telemetry_queue.init(g_cfg.queue_max_size);
  g_worker_thread = std::thread(telemetry_http_worker);
  fr_args_t args = init_fr_args(argc, argv);
  init_xapp_api(&args);
  sleep(1);
  e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
  std::unique_ptr<e2_node_arr_xapp_t, decltype(&free_e2_node_arr_xapp)>
      nodes_guard(&nodes, free_e2_node_arr_xapp);
  if (nodes.len == 0) {
    std::cerr << "[Erro] Nenhum no E2 conectado ao Near-RT RIC.\n";
    g_telemetry_queue.shutdown();
    if (g_worker_thread.joinable())
      g_worker_thread.join();
    curl_global_cleanup();
    return 1;
  }
  std::cout << "=== xApp Throughput & SLA Monitor v1.0 (C++17) Iniciado ===\n";
  std::cout << "Backend: " << g_cfg.backend_url
            << " | Periodo: " << g_cfg.report_period_ms << " ms"
            << " | SLA DL: " << g_cfg.sla_min_dl_kbps << " kbps"
            << " | Fila Max: " << g_cfg.queue_max_size << "\n";
  constexpr int KPM_RAN_FUNCTION_ID = 2;
  for (size_t i = 0; i < nodes.len; ++i) {
    e2_node_connected_xapp_t *n = &nodes.n[i];
    for (size_t idx = 0; idx < n->len_rf; ++idx) {
      if (n->rf[idx].id != KPM_RAN_FUNCTION_ID)
        continue;
      const auto &kpm_def = n->rf[idx].defn.kpm;
      for (size_t j = 0; j < kpm_def.sz_ric_report_style_list; ++j) {
        const auto *report_item = &kpm_def.ric_report_style_list[j];
        auto style = report_item->report_style_type;
        if (style != STYLE_1_RIC_SERVICE_REPORT &&
            style != STYLE_4_RIC_SERVICE_REPORT) {
          continue;
        }
        std::cout << "[E2-DISC] Report Style " << (style + 1) << " anuncia "
                  << report_item->meas_info_for_action_lst_len << " metricas: ";
        for (size_t m = 0; m < report_item->meas_info_for_action_lst_len; ++m) {
          std::string mname(
              reinterpret_cast<const char *>(
                  report_item->meas_info_for_action_lst[m].name.buf),
              report_item->meas_info_for_action_lst[m].name.len);
          std::cout << mname
                    << (m + 1 < report_item->meas_info_for_action_lst_len
                            ? ", "
                            : "\n");
        }
        kpm_sub_data_t kpm_sub = build_kpm_subscription(report_item);
        sm_ans_xapp_t ans = report_sm_xapp_api(&n->id, KPM_RAN_FUNCTION_ID,
                                               &kpm_sub, sm_cb_kpm);
        if (ans.success) {
          std::cout << "[E2-SUB] Assinatura E2SM-KPM ativa (Report Style "
                    << (style + 1) << ")\n";
        }
        free_kpm_sub_data(&kpm_sub);
      }
    }
  }
  xapp_wait_end_api();
  while (!try_stop_xapp_api()) {
    usleep(1000);
  }
  g_telemetry_queue.shutdown();
  if (g_worker_thread.joinable()) {
    g_worker_thread.join();
  }
  curl_global_cleanup();
  return 0;
}