#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <deque>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>

extern "C" {
#include "e42_xapp_api.h"
#include "sm/rc_sm/ie/ir/ran_param_list.h"
#include "time_now_us.h"
}

namespace {

enum rc_ctrl_service_style_1_local_e {
  QoS_flow_mapping_configuration_7_6_2_1 = 2,
};

enum qos_flow_mapping_conf_local_e {
  DRB_ID_8_4_2_2 = 1,
  LIST_OF_QOS_FLOWS_MOD_IN_DRB_8_4_2_2 = 2,
  QOS_FLOW_ITEM_8_4_2_2 = 3,
  QOS_FLOW_ID_8_4_2_2 = 4,
  QOS_FLOW_MAPPING_IND_8_4_2_2 = 5,
};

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
  std::string telemetry_url =
      get_env_str("XAPP_BACKEND_URL", "http://localhost:8080/api/v1/telemetry");
  std::string control_actions_url =
      get_env_str("XAPP_CONTROL_ACTIONS_URL",
                  "http://localhost:8080/api/v1/control-actions");
  std::string source_node_id =
      get_env_str("XAPP_SOURCE_NODE_ID", "flexric-e2-node");
  uint32_t report_period_ms =
      static_cast<uint32_t>(get_env_uint64("XAPP_REPORT_PERIOD_MS", 1000));
  double sla_min_dl_kbps = get_env_double("XAPP_SLA_MIN_DL_KBPS", 2000.00);
  size_t queue_max_size =
      static_cast<size_t>(get_env_uint64("XAPP_QUEUE_MAX_SIZE", 1000));

  uint32_t rc_trigger_samples =
      static_cast<uint32_t>(get_env_uint64("XAPP_RC_TRIGGER_SAMPLES", 3));
  uint32_t rc_verify_samples =
      static_cast<uint32_t>(get_env_uint64("XAPP_RC_VERIFY_SAMPLES", 3));
  std::string a1_policy_url = get_env_str(
      "XAPP_A1_POLICY_URL", "http://localhost:8080/api/v1/a1/policies/active");
  int64_t rc_cooldown_ms =
      static_cast<int64_t>(get_env_uint64("XAPP_RC_COOLDOWN_MS", 15000));
  bool control_enabled = true;
  uint64_t target_ue_id = 0;
  uint32_t simulate_extra_ues =
      static_cast<uint32_t>(get_env_uint64("XAPP_SIMULATE_EXTRA_UES", 2));
  std::string active_policy_name = "FWA Default Downlink SLA Policy";
  int64_t last_enforced_updated_at = 0;
};

XappConfig g_cfg;
std::mutex g_policy_mtx;
std::atomic<bool> g_a1_stop{false};
std::thread g_a1_thread;

struct HttpOutboxItem {
  std::string url;
  std::string tag;
  std::string json_payload;
};

class BoundedHttpQueue {
public:
  void init(size_t max_capacity) {
    std::lock_guard<std::mutex> lock(mtx_);
    max_capacity_ = max_capacity > 0 ? max_capacity : 1000;
    stop_ = false;
  }

  void push(HttpOutboxItem &&item) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (queue_.size() >= max_capacity_) {
      queue_.pop_front();
      dropped_count_.fetch_add(1, std::memory_order_relaxed);
    }
    queue_.push_back(std::move(item));
    cv_.notify_one();
  }

  bool pop(HttpOutboxItem &out) {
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
  std::deque<HttpOutboxItem> queue_;
  mutable std::mutex mtx_;
  std::condition_variable cv_;
  bool stop_{false};
  std::atomic<uint64_t> dropped_count_{0};
};

BoundedHttpQueue g_http_queue;
std::thread g_worker_thread;
std::atomic<uint64_t> g_event_seq{0};

std::string generate_uuid_v4() {
  static thread_local std::mt19937_64 rng(std::random_device{}());
  std::uniform_int_distribution<uint64_t> dist;
  uint64_t part1 = dist(rng);
  uint64_t part2 = dist(rng);

  part1 = (part1 & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
  part2 = (part2 & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;

  std::ostringstream oss;
  oss << std::hex << std::setfill('0') << std::setw(8) << (part1 >> 32) << "-"
      << std::setw(4) << ((part1 >> 16) & 0xFFFF) << "-" << std::setw(4)
      << (part1 & 0xFFFF) << "-" << std::setw(4) << (part2 >> 48) << "-"
      << std::setw(12) << (part2 & 0x0000FFFFFFFFFFFFULL);
  return oss.str();
}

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

size_t curl_write_to_string(void *contents, size_t size, size_t nmemb,
                            void *userp) {
  size_t total = size * nmemb;
  static_cast<std::string *>(userp)->append(static_cast<char *>(contents),
                                            total);
  return total;
}

std::optional<int64_t> extract_json_int64(const std::string &json,
                                          const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":";
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
    pos++;
  size_t end = pos;
  while (end < json.size() && (std::isdigit(json[end]) || json[end] == '-'))
    end++;
  if (end == pos)
    return std::nullopt;
  try {
    return std::stoll(json.substr(pos, end - pos));
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<double> extract_json_number(const std::string &json,
                                          const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":";
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
    pos++;
  size_t end = pos;
  while (end < json.size() &&
         (std::isdigit(json[end]) || json[end] == '.' || json[end] == '-'))
    end++;
  if (end == pos)
    return std::nullopt;
  try {
    return std::stod(json.substr(pos, end - pos));
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<bool> extract_json_bool(const std::string &json,
                                      const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":";
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t'))
    pos++;
  if (json.compare(pos, 4, "true") == 0)
    return true;
  if (json.compare(pos, 5, "false") == 0)
    return false;
  return std::nullopt;
}

std::optional<std::string> extract_json_string(const std::string &json,
                                               const std::string &key) {
  const std::string Q(1, 34);
  std::string pattern = Q + key + Q + ":" + Q;
  size_t pos = json.find(pattern);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += pattern.size();
  size_t end = json.find(Q, pos);
  if (end == std::string::npos)
    return std::nullopt;
  return json.substr(pos, end - pos);
}

void a1_policy_sync_worker() {
  CURL *curl = curl_easy_init();
  if (!curl)
    return;

  curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 600L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 300L);

  while (!g_a1_stop.load(std::memory_order_relaxed)) {
    std::string response_body;
    curl_easy_setopt(curl, CURLOPT_URL, g_cfg.a1_policy_url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_to_string);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_body);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    if (res == CURLE_OK && http_code == 200 && !response_body.empty()) {
      auto sla_opt = extract_json_number(response_body, "slaMinDlKbps");
      auto trig_opt = extract_json_number(response_body, "triggerSamples");
      auto ver_opt = extract_json_number(response_body, "verifySamples");
      auto cd_opt = extract_json_number(response_body, "cooldownMs");
      auto en_opt = extract_json_bool(response_body, "controlEnabled");
      auto target_opt = extract_json_int64(response_body, "targetUeId");
      auto upd_opt = extract_json_number(response_body, "updatedAtMs");
      auto status_opt = extract_json_string(response_body, "enforcementStatus");
      auto name_opt = extract_json_string(response_body, "policyName");

      if (sla_opt && trig_opt && ver_opt && cd_opt && en_opt) {
        int64_t updated_at = upd_opt ? static_cast<int64_t>(*upd_opt) : 0;
        bool need_ack = false;

        {
          std::lock_guard<std::mutex> lock(g_policy_mtx);
          g_cfg.sla_min_dl_kbps = *sla_opt;
          g_cfg.rc_trigger_samples = static_cast<uint32_t>(*trig_opt);
          g_cfg.rc_verify_samples = static_cast<uint32_t>(*ver_opt);
          g_cfg.rc_cooldown_ms = static_cast<int64_t>(*cd_opt);
          g_cfg.control_enabled = *en_opt;
          g_cfg.target_ue_id = (target_opt && *target_opt > 0)
                                   ? static_cast<uint64_t>(*target_opt)
                                   : 0;
          if (name_opt)
            g_cfg.active_policy_name = *name_opt;

          if (updated_at != g_cfg.last_enforced_updated_at ||
              (status_opt && *status_opt != "ENFORCED")) {
            g_cfg.last_enforced_updated_at = updated_at;
            need_ack = true;
          }
        }

        if (need_ack) {
          const std::string Q(1, 34);
          std::string ack_url = g_cfg.a1_policy_url + "/ack";
          std::string ack_payload = "{" + Q + "updatedAtMs" + Q + ":" +
                                    std::to_string(updated_at) + "}";

          struct curl_slist *headers =
              curl_slist_append(nullptr, "Content-Type: application/json");
          curl_easy_setopt(curl, CURLOPT_URL, ack_url.c_str());
          curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
          curl_easy_setopt(curl, CURLOPT_POSTFIELDS, ack_payload.c_str());
          curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                           static_cast<long>(ack_payload.size()));
          std::string discard;
          curl_easy_setopt(curl, CURLOPT_WRITEDATA, &discard);

          if (curl_easy_perform(curl) == CURLE_OK) {
            std::cout << std::endl
                      << "[A1-POLICY ENFORCED] Politica ativa: "
                      << g_cfg.active_policy_name
                      << " | SLA=" << g_cfg.sla_min_dl_kbps << " kbps"
                      << " | Trigger=" << g_cfg.rc_trigger_samples
                      << " | Cooldown=" << g_cfg.rc_cooldown_ms << " ms"
                      << " | Controle="
                      << (g_cfg.control_enabled ? "ATIVO" : "OBSERVACAO")
                      << std::endl;
          }
          curl_slist_free_all(headers);
          curl_easy_setopt(curl, CURLOPT_HTTPHEADER, nullptr);
        }
      }
    }

    for (int s = 0; s < 20 && !g_a1_stop.load(std::memory_order_relaxed); ++s) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }

  curl_easy_cleanup(curl);
}

void http_outbox_worker() {
  CURL *curl = curl_easy_init();
  struct curl_slist *headers = nullptr;

  if (curl) {
    headers = curl_slist_append(headers, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 500L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 250L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
  }

  HttpOutboxItem item;
  while (g_http_queue.pop(item)) {
    if (!curl)
      continue;

    curl_easy_setopt(curl, CURLOPT_URL, item.url.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, item.json_payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                     static_cast<long>(item.json_payload.size()));

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
      std::cerr << item.tag << " -> [HTTP] Offline (" << curl_easy_strerror(res)
                << ") | Dropped=" << g_http_queue.dropped_count() << "\n";
    } else {
      long http_code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
      if (item.tag.find("[E2SM-RC]") != std::string::npos || http_code >= 400) {
        std::cout << item.tag << " -> [HTTP] " << http_code << "\n";
      }
    }
  }

  if (headers)
    curl_slist_free_all(headers);
  if (curl)
    curl_easy_cleanup(curl);
}

seq_ran_param_t build_drb_id_param(int64_t drb_id) {
  seq_ran_param_t drb_param{};
  drb_param.ran_param_id = DRB_ID_8_4_2_2;
  drb_param.ran_param_val.type = ELEMENT_KEY_FLAG_TRUE_RAN_PARAMETER_VAL_TYPE;
  drb_param.ran_param_val.flag_true = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  drb_param.ran_param_val.flag_true->type = INTEGER_RAN_PARAMETER_VALUE;
  drb_param.ran_param_val.flag_true->int_ran = drb_id;
  return drb_param;
}

seq_ran_param_t build_qos_flows_param(int64_t qfi, int64_t mapping_ind) {
  seq_ran_param_t qos_param{};
  qos_param.ran_param_id = LIST_OF_QOS_FLOWS_MOD_IN_DRB_8_4_2_2;
  qos_param.ran_param_val.type = LIST_RAN_PARAMETER_VAL_TYPE;
  qos_param.ran_param_val.lst =
      static_cast<ran_param_list_t *>(calloc(1, sizeof(ran_param_list_t)));

  ran_param_list_t *rpl = qos_param.ran_param_val.lst;
  rpl->sz_lst_ran_param = 1;
  rpl->lst_ran_param =
      static_cast<lst_ran_param_t *>(calloc(1, sizeof(lst_ran_param_t)));

  rpl->lst_ran_param[0].ran_param_struct.sz_ran_param_struct = 2;
  rpl->lst_ran_param[0].ran_param_struct.ran_param_struct =
      static_cast<seq_ran_param_t *>(calloc(2, sizeof(seq_ran_param_t)));

  seq_ran_param_t *rps =
      rpl->lst_ran_param[0].ran_param_struct.ran_param_struct;

  rps[0].ran_param_id = QOS_FLOW_ID_8_4_2_2;
  rps[0].ran_param_val.type = ELEMENT_KEY_FLAG_TRUE_RAN_PARAMETER_VAL_TYPE;
  rps[0].ran_param_val.flag_true = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  rps[0].ran_param_val.flag_true->type = INTEGER_RAN_PARAMETER_VALUE;
  rps[0].ran_param_val.flag_true->int_ran = qfi;

  rps[1].ran_param_id = QOS_FLOW_MAPPING_IND_8_4_2_2;
  rps[1].ran_param_val.type = ELEMENT_KEY_FLAG_FALSE_RAN_PARAMETER_VAL_TYPE;
  rps[1].ran_param_val.flag_false = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  rps[1].ran_param_val.flag_false->type = INTEGER_RAN_PARAMETER_VALUE;
  rps[1].ran_param_val.flag_false->int_ran = mapping_ind;

  return qos_param;
}

rc_ctrl_req_data_t *build_rc_qos_ctrl_req(const ue_id_e2sm_t *target_ue,
                                          int64_t drb_id, int64_t qfi) {
  auto *ctrl_req =
      static_cast<rc_ctrl_req_data_t *>(calloc(1, sizeof(rc_ctrl_req_data_t)));

  ctrl_req->hdr.format = FORMAT_1_E2SM_RC_CTRL_HDR;
  ctrl_req->hdr.frmt_1.ric_style_type = 1;
  ctrl_req->hdr.frmt_1.ctrl_act_id = QoS_flow_mapping_configuration_7_6_2_1;
  if (target_ue != nullptr) {
    ctrl_req->hdr.frmt_1.ue_id = cp_ue_id_e2sm(target_ue);
  }

  ctrl_req->msg.format = FORMAT_1_E2SM_RC_CTRL_MSG;
  ctrl_req->msg.frmt_1.sz_ran_param = 2;
  ctrl_req->msg.frmt_1.ran_param =
      static_cast<seq_ran_param_t *>(calloc(2, sizeof(seq_ran_param_t)));
  ctrl_req->msg.frmt_1.ran_param[0] = build_drb_id_param(drb_id);
  ctrl_req->msg.frmt_1.ran_param[1] = build_qos_flows_param(qfi, 1);

  return ctrl_req;
}

static seq_ran_param_t make_rc_int_param(uint32_t id, int64_t val) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = ELEMENT_KEY_FLAG_FALSE_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.flag_false = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  p.ran_param_val.flag_false->type = INTEGER_RAN_PARAMETER_VALUE;
  p.ran_param_val.flag_false->int_ran = val;
  return p;
}

static seq_ran_param_t make_rc_oct_param(uint32_t id,
                                         const std::vector<uint8_t> &bytes) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = ELEMENT_KEY_FLAG_FALSE_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.flag_false = static_cast<ran_parameter_value_t *>(
      calloc(1, sizeof(ran_parameter_value_t)));
  p.ran_param_val.flag_false->type = OCTET_STRING_RAN_PARAMETER_VALUE;
  p.ran_param_val.flag_false->octet_str_ran.len = bytes.size();
  p.ran_param_val.flag_false->octet_str_ran.buf =
      static_cast<uint8_t *>(calloc(bytes.size(), sizeof(uint8_t)));
  std::memcpy(p.ran_param_val.flag_false->octet_str_ran.buf, bytes.data(),
              bytes.size());
  return p;
}

static seq_ran_param_t
make_rc_struct_param(uint32_t id, std::vector<seq_ran_param_t> fields) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = STRUCTURE_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.strct =
      static_cast<ran_param_struct_t *>(calloc(1, sizeof(ran_param_struct_t)));
  p.ran_param_val.strct->sz_ran_param_struct = fields.size();
  p.ran_param_val.strct->ran_param_struct = static_cast<seq_ran_param_t *>(
      calloc(fields.size(), sizeof(seq_ran_param_t)));
  for (size_t i = 0; i < fields.size(); ++i) {
    p.ran_param_val.strct->ran_param_struct[i] = fields[i];
  }
  return p;
}

static seq_ran_param_t
make_rc_list_param(uint32_t id, std::vector<seq_ran_param_t> item_fields) {
  seq_ran_param_t p{};
  p.ran_param_id = id;
  p.ran_param_val.type = LIST_RAN_PARAMETER_VAL_TYPE;
  p.ran_param_val.lst =
      static_cast<ran_param_list_t *>(calloc(1, sizeof(ran_param_list_t)));
  p.ran_param_val.lst->sz_lst_ran_param = 1;
  p.ran_param_val.lst->lst_ran_param =
      static_cast<lst_ran_param_t *>(calloc(1, sizeof(lst_ran_param_t)));
  p.ran_param_val.lst->lst_ran_param[0].ran_param_struct.sz_ran_param_struct =
      item_fields.size();
  p.ran_param_val.lst->lst_ran_param[0].ran_param_struct.ran_param_struct =
      static_cast<seq_ran_param_t *>(
          calloc(item_fields.size(), sizeof(seq_ran_param_t)));
  for (size_t i = 0; i < item_fields.size(); ++i) {
    p.ran_param_val.lst->lst_ran_param[0].ran_param_struct.ran_param_struct[i] =
        item_fields[i];
  }
  return p;
}

rc_ctrl_req_data_t *build_rc_prb_quota_ctrl_req(const ue_id_e2sm_t *target_ue,
                                                int64_t min_prb_pct,
                                                int64_t max_prb_pct,
                                                int64_t ded_prb_pct) {
  auto *ctrl_req =
      static_cast<rc_ctrl_req_data_t *>(calloc(1, sizeof(rc_ctrl_req_data_t)));

  ctrl_req->hdr.format = FORMAT_1_E2SM_RC_CTRL_HDR;
  ctrl_req->hdr.frmt_1.ric_style_type = 2;
  ctrl_req->hdr.frmt_1.ctrl_act_id = 6;
  if (target_ue != nullptr) {
    if (target_ue->type == GNB_DU_UE_ID_E2SM) {
      ctrl_req->hdr.frmt_1.ue_id = cp_ue_id_e2sm(target_ue);
    } else if (target_ue->type == GNB_UE_ID_E2SM) {
      ctrl_req->hdr.frmt_1.ue_id.type = GNB_DU_UE_ID_E2SM;
      uint64_t f1ap_id = (target_ue->gnb.gnb_cu_ue_f1ap_lst != nullptr)
                             ? *(target_ue->gnb.gnb_cu_ue_f1ap_lst)
                             : ((target_ue->gnb.amf_ue_ngap_id > 0)
                                    ? target_ue->gnb.amf_ue_ngap_id
                                    : 1);
      ctrl_req->hdr.frmt_1.ue_id.gnb_du.gnb_cu_ue_f1ap = f1ap_id;
    } else {
      ctrl_req->hdr.frmt_1.ue_id.type = GNB_DU_UE_ID_E2SM;
      ctrl_req->hdr.frmt_1.ue_id.gnb_du.gnb_cu_ue_f1ap = 1;
    }
  }

  seq_ran_param_t sst_param = make_rc_oct_param(9, {0x01});
  seq_ran_param_t snssai_param = make_rc_struct_param(8, {sst_param});
  seq_ran_param_t plmn_param = make_rc_oct_param(7, {0x00, 0xF1, 0x10});

  seq_ran_param_t member_struct =
      make_rc_struct_param(6, {plmn_param, snssai_param});
  seq_ran_param_t member_list = make_rc_list_param(5, {member_struct});
  seq_ran_param_t rrm_policy = make_rc_struct_param(3, {member_list});

  seq_ran_param_t min_prb = make_rc_int_param(11, min_prb_pct);
  seq_ran_param_t max_prb = make_rc_int_param(12, max_prb_pct);
  seq_ran_param_t ded_prb = make_rc_int_param(13, ded_prb_pct);

  seq_ran_param_t ratio_group =
      make_rc_struct_param(2, {rrm_policy, min_prb, max_prb, ded_prb});
  seq_ran_param_t ratio_list = make_rc_list_param(1, {ratio_group});

  ctrl_req->msg.format = FORMAT_1_E2SM_RC_CTRL_MSG;
  ctrl_req->msg.frmt_1.sz_ran_param = 1;
  ctrl_req->msg.frmt_1.ran_param =
      static_cast<seq_ran_param_t *>(calloc(1, sizeof(seq_ran_param_t)));
  ctrl_req->msg.frmt_1.ran_param[0] = ratio_list;

  return ctrl_req;
}

// Helpers auxiliares para alocar nós da árvore ASN.1 E2SM-RC com segurança
// (compatível com free_rc_ctrl_req_data)

struct ActiveE2Node {
  bool valid{false};
  global_e2_node_id_t id{};
  bool supports_rc_style_1{false};
};

ActiveE2Node g_active_node;
std::atomic<double> g_cell_prb_dl_used{-1.0};
std::atomic<double> g_cell_prb_dl_avail{-1.0};
std::atomic<double> g_cell_prb_dl_pct{-1.0};
std::mutex g_rc_mtx;

struct PendingVerification {
  std::string action_id;
  std::string correlation_id;
  uint64_t ue_id{0};
  std::string trigger_reason;
  std::string action_type;
  std::string payload_sent;
  std::string request_status;
  double before_dl_kbps{0.0};
  double before_ul_kbps{0.0};
  int64_t created_at_ms{0};
  uint32_t samples_remaining{0};
  bool is_rollback{false};
};
struct UeControlContext {
  int prb_step{0}; // 0=Baseline(20/0), 1=(40/10), 2=(60/20), 3=(80/30)
  uint32_t consecutive_healthy{
      0}; // Contador de amostras >= SLA para rollback limpo
  uint32_t consecutive_degraded{0};
  int64_t cooldown_until_ms{0};
  std::optional<PendingVerification> pending_verify;
};
std::map<uint64_t, UeControlContext> g_ue_ctrl_map;
void enqueue_control_action_audit(
    const std::string &action_id, const std::string &correlation_id,
    uint64_t ue_id, const std::string &trigger_reason,
    const std::string &action_type, const std::string &payload_sent,
    const std::string &request_status, const std::string &execution_result,
    const std::string &before_json, const std::string &after_json,
    int64_t created_at_ms, std::optional<int64_t> completed_at_ms) {

  const std::string Q(1, 34);
  std::string exec_json =
      execution_result.empty() ? "null" : (Q + execution_result + Q);
  std::string after_val =
      after_json.empty() ? "null" : (Q + escape_json(after_json) + Q);
  std::string comp_val =
      completed_at_ms.has_value() ? std::to_string(*completed_at_ms) : "null";

  std::ostringstream oss;
  oss << "{" << Q << "actionId" << Q << ":" << Q << action_id << Q << "," << Q
      << "correlationId" << Q << ":" << Q << escape_json(correlation_id) << Q
      << "," << Q << "ueId" << Q << ":" << ue_id << "," << Q << "cellId" << Q
      << ":" << Q << escape_json(g_cfg.source_node_id) << Q << "," << Q
      << "policyId" << Q << ":" << Q << escape_json(g_cfg.active_policy_name)
      << Q << "," << Q << "triggerReason" << Q << ":" << Q
      << escape_json(trigger_reason) << Q << "," << Q << "actionType" << Q
      << ":" << Q << escape_json(action_type) << Q << "," << Q << "payloadSent"
      << Q << ":" << Q << escape_json(payload_sent) << Q << "," << Q
      << "requestStatus" << Q << ":" << Q << request_status << Q << "," << Q
      << "executionResult" << Q << ":" << exec_json << "," << Q
      << "beforeMetricsJson" << Q << ":" << Q << escape_json(before_json) << Q
      << "," << Q << "afterMetricsJson" << Q << ":" << after_val << "," << Q
      << "createdAtMs" << Q << ":" << created_at_ms << "," << Q
      << "completedAtMs" << Q << ":" << comp_val << "}";

  g_http_queue.push(HttpOutboxItem{
      g_cfg.control_actions_url,
      "[E2SM-RC] UE=" + std::to_string(ue_id) + " | " + action_type + " [" +
          request_status + "/" +
          (execution_result.empty() ? "PENDING" : execution_result) + "]",
      oss.str()});
}

bool send_rc_control_command(const ue_id_e2sm_t *ue_e2sm, int64_t drb_id,
                             int64_t qfi, int64_t override_min_prb = -1,
                             int64_t override_ded_prb = -1) {
  (void)drb_id;
  if (!g_active_node.valid || !g_active_node.supports_rc_style_1 ||
      g_active_node.id.type != ngran_gNB_DU) {
    std::cerr << "[E2SM-RC SKIP] Controle ignorado: O-DU (ngran_gNB_DU) nao "
                 "selecionado.\n";
    return false;
  }

  constexpr int RC_RAN_FUNCTION_ID = 3;
  int64_t min_prb =
      (override_min_prb >= 0) ? override_min_prb : ((qfi > 1) ? 60 : 0);
  int64_t ded_prb =
      (override_ded_prb >= 0) ? override_ded_prb : ((qfi > 1) ? 20 : 0);

  rc_ctrl_req_data_t *ctrl_req =
      build_rc_prb_quota_ctrl_req(ue_e2sm, min_prb, 100, ded_prb);

  // Redireciona temporariamente stdout para detectar CONTROL-FAILURE emitido
  // pelo agente FlexRIC
  fflush(stdout);
  int saved_stdout = dup(STDOUT_FILENO);
  int pipefd[2];
  bool has_pipe = (pipe(pipefd) == 0);
  if (has_pipe) {
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
  }

  sm_ans_xapp_t ans =
      control_sm_xapp_api(&g_active_node.id, RC_RAN_FUNCTION_ID, ctrl_req);

  fflush(stdout);
  std::string captured;
  if (has_pipe) {
    dup2(saved_stdout, STDOUT_FILENO);
    close(saved_stdout);
    char buf[512];
    ssize_t n;
    while ((n = read(pipefd[0], buf, sizeof(buf) - 1)) > 0) {
      buf[n] = '\0';
      captured += buf;
    }
    close(pipefd[0]);
    if (!captured.empty()) {
      std::cout << captured;
    }
  } else if (saved_stdout >= 0) {
    close(saved_stdout);
  }

  free_rc_ctrl_req_data(ctrl_req);
  free(ctrl_req);

  if (!ans.success || captured.find("CONTROL-FAILURE") != std::string::npos) {
    return false;
  }
  return true;
}
void evaluate_rc_closed_loop(uint64_t ue_id, const ue_id_e2sm_t *ue_e2sm,
                             double dl_kbps, double ul_kbps,
                             const std::string &correlation_id,
                             int64_t now_ms) {
  double cur_sla = 2000.0;
  uint32_t cur_trigger = 3;
  uint32_t cur_verify = 3;
  int64_t cur_cooldown = 15000;
  bool cur_enabled = true;
  uint64_t cur_target_ue = 0;
  std::string cur_policy_name = "FWA Default Downlink SLA Policy";
  int64_t cur_policy_ver = 0;
  {
    std::lock_guard<std::mutex> plock(g_policy_mtx);
    cur_sla = g_cfg.sla_min_dl_kbps;
    cur_trigger = g_cfg.rc_trigger_samples;
    cur_verify = g_cfg.rc_verify_samples;
    cur_cooldown = g_cfg.rc_cooldown_ms;
    cur_enabled = g_cfg.control_enabled;
    cur_target_ue = g_cfg.target_ue_id;
    cur_policy_name = g_cfg.active_policy_name;
    cur_policy_ver = g_cfg.last_enforced_updated_at;
  }

  // Tabela de degraus RRM: {MinPRB%, DedPRB%} (todos > 0 para conformidade RRM
  // no O-DU)
  constexpr int kMinPrbSteps[4] = {25, 45, 65, 85};
  constexpr int kDedPrbSteps[4] = {5, 10, 20, 30};

  std::lock_guard<std::mutex> lock(g_rc_mtx);
  UeControlContext &ctx = g_ue_ctrl_map[ue_id];
  const std::string Q(1, 34);

  // 1. Janela de observacao pos-atuacao
  // 1. Janela de observacao pos-atuacao
  if (ctx.pending_verify.has_value()) {
    // Nao avalia eficacia durante silencio entre rajadas (0 kbps)
    if (dl_kbps <= 0.01 && ul_kbps <= 0.01) {
      return;
    }

    PendingVerification &pv = ctx.pending_verify.value();
    if (pv.samples_remaining > 1) {
      pv.samples_remaining--;
      return;
    }

    double delta_pct =
        (pv.before_dl_kbps > 0.01)
            ? ((dl_kbps - pv.before_dl_kbps) / pv.before_dl_kbps) * 100.0
            : 0.0;

    std::string efficacy = "UNCHANGED";
    if (pv.is_rollback) {
      efficacy = (dl_kbps >= pv.before_dl_kbps || dl_kbps >= cur_sla)
                     ? "REVERTED_VERIFIED"
                     : "REVERTED_LOW_DL";
    } else if (delta_pct > 5.0 || dl_kbps >= cur_sla) {
      efficacy = "IMPROVED";
    } else if (delta_pct < -5.0) {
      efficacy = "DEGRADED";
    }

    if (pv.is_rollback) {
      ctx.cooldown_until_ms =
          std::max(ctx.cooldown_until_ms, now_ms + (cur_cooldown * 2));
      ctx.consecutive_degraded = 0;
      ctx.consecutive_healthy = 0;
    }

    std::string final_state =
        pv.is_rollback
            ? "ROLLED_BACK"
            : ((efficacy == "DEGRADED") ? "ROLLED_BACK" : "EXECUTED");

    std::ostringstream before_ss, after_ss;
    before_ss << std::fixed << std::setprecision(2) << "{" << Q << "dl_kbps"
              << Q << ":" << pv.before_dl_kbps << "," << Q << "ul_kbps" << Q
              << ":" << pv.before_ul_kbps << "}";
    after_ss << std::fixed << std::setprecision(2) << "{" << Q << "dl_kbps" << Q
             << ":" << dl_kbps << "," << Q << "ul_kbps" << Q << ":" << ul_kbps
             << "," << Q << "delta_pct" << Q << ":" << delta_pct << "," << Q
             << "efficacy" << Q << ":" << Q << efficacy << Q << "}";

    std::cout << std::endl
              << "[E2SM-RC VERIFY" << (pv.is_rollback ? " ROLLBACK" : "")
              << "] UE=" << ue_id << " | Step=" << ctx.prb_step
              << " | Before=" << pv.before_dl_kbps << " kbps"
              << " -> After=" << dl_kbps << " kbps" << " | Eficacia=["
              << efficacy << "] | Estado=[" << final_state << "]" << std::endl;

    enqueue_control_action_audit(
        pv.action_id, pv.correlation_id, ue_id, pv.trigger_reason,
        pv.action_type, pv.payload_sent, pv.request_status, final_state,
        before_ss.str(), after_ss.str(), pv.created_at_ms, now_ms);

    // Se degradou apos atuacao, reverte imediatamente ao baseline (Step 0 ->
    // MinPRB=25%, DedPRB=5%)
    if (efficacy == "DEGRADED" && !pv.is_rollback) {
      ctx.prb_step = 0;
      std::string rb_id = generate_uuid_v4();
      std::string rb_reason =
          "Rollback automatico: degradacao apos intervencao (" + pv.action_id +
          ")";
      std::string rb_payload = "{" + Q + "style" + Q + ":2," + Q + "min_prb" +
                               Q + ":25," + Q + "ded_prb" + Q + ":5," + Q +
                               "mode" + Q + ":" + Q + "ROLLBACK" + Q + "}";
      bool rb_ok = send_rc_control_command(ue_e2sm, 5, 1, kMinPrbSteps[0],
                                           kDedPrbSteps[0]);
      std::string rb_status = rb_ok ? "ACKED" : "REJECTED";

      std::ostringstream rb_pending_ss;
      rb_pending_ss << "{" << Q << "efficacy" << Q << ":" << Q
                    << "PENDING_VERIFY" << Q << "}";

      std::cout << "[E2SM-RC ROLLBACK] UE=" << ue_id
                << " | Revertendo cota -> MinPRB=25%, DedPRB=5% | Protocolo="
                << rb_status << std::endl;

      if (rb_ok) {
        enqueue_control_action_audit(rb_id, correlation_id, ue_id, rb_reason,
                                     "RC_STYLE2_PRB_QUOTA_ROLLBACK", rb_payload,
                                     rb_status, "OBSERVING", after_ss.str(),
                                     rb_pending_ss.str(), now_ms, std::nullopt);

        ctx.pending_verify = PendingVerification{rb_id,
                                                 correlation_id,
                                                 ue_id,
                                                 rb_reason,
                                                 "RC_STYLE2_PRB_QUOTA_ROLLBACK",
                                                 rb_payload,
                                                 rb_status,
                                                 dl_kbps,
                                                 ul_kbps,
                                                 now_ms,
                                                 cur_verify,
                                                 true};
        return;
      } else {
        enqueue_control_action_audit(rb_id, correlation_id, ue_id, rb_reason,
                                     "RC_STYLE2_PRB_QUOTA_ROLLBACK", rb_payload,
                                     rb_status, "FAILED", after_ss.str(), "",
                                     now_ms, now_ms);
      }
    }

    ctx.pending_verify.reset();
    return;
  }

  // 2. Ignora amostras ociosas (sem trafego ativo)
  if (dl_kbps <= 0.01 && ul_kbps <= 0.01) {
    ctx.consecutive_degraded = 0;
    ctx.consecutive_healthy = 0;
    return;
  }

  if (!cur_enabled || (cur_target_ue != 0 && cur_target_ue != ue_id)) {
    ctx.consecutive_degraded = 0;
    ctx.consecutive_healthy = 0;
    return;
  }

  // 3. Avaliacao de SLA: Degradacao vs Recuperacao (Rollback)
  bool is_rollback_trigger = false;
  int next_step = ctx.prb_step;

  if (dl_kbps < cur_sla) {
    ctx.consecutive_degraded++;
    ctx.consecutive_healthy = 0;

    if (ctx.consecutive_degraded < cur_trigger) {
      return;
    }
    if (now_ms < ctx.cooldown_until_ms) {
      return;
    }

    // Guarda de Idempotencia: se ja atingiu o degrau maximo (Step 3), nao
    // reenvia comando duplicado
    if (ctx.prb_step >= 3) {
      ctx.consecutive_degraded = 0;
      return;
    }
    next_step = ctx.prb_step + 1;
  } else {
    ctx.consecutive_degraded = 0;
    // Se esta operando com cota elevada (Step > 0) e o trafego normalizou,
    // libera PRBs apos cur_trigger amostras
    if (ctx.prb_step > 0) {
      ctx.consecutive_healthy++;
      if (ctx.consecutive_healthy < cur_trigger ||
          now_ms < ctx.cooldown_until_ms) {
        return;
      }
      next_step = 0;
      is_rollback_trigger = true;
    } else {
      ctx.consecutive_healthy = 0;
      return;
    }
  }

  const int target_min_prb = kMinPrbSteps[next_step];
  const int target_ded_prb = kDedPrbSteps[next_step];

  ctx.consecutive_degraded = 0;
  ctx.consecutive_healthy = 0;
  ctx.cooldown_until_ms = now_ms + cur_cooldown;

  std::string action_id = generate_uuid_v4();
  std::ostringstream trig_ss;
  trig_ss << std::fixed << std::setprecision(2) << "[" << cur_policy_name
          << "] ";
  if (is_rollback_trigger) {
    trig_ss << cur_trigger << " amostras DL >= " << cur_sla
            << " kbps (liberando cota Step " << ctx.prb_step << "->0)";
  } else {
    trig_ss << cur_trigger << " amostras DL < " << cur_sla
            << " kbps (escalonando Step " << ctx.prb_step << "->" << next_step
            << ")";
  }
  std::string trigger_reason = trig_ss.str();
  std::string action_type = is_rollback_trigger ? "RC_STYLE2_PRB_QUOTA_ROLLBACK"
                                                : "RC_STYLE2_SLICE_PRB_QUOTA";
  std::string payload_sent =
      "{" + Q + "style" + Q + ":2," + Q + "step" + Q + ":" +
      std::to_string(next_step) + "," + Q + "min_prb" + Q + ":" +
      std::to_string(target_min_prb) + "," + Q + "ded_prb" + Q + ":" +
      std::to_string(target_ded_prb) + "," + Q + "a1_ver" + Q + ":" +
      std::to_string(cur_policy_ver) + "}";

  bool acked = send_rc_control_command(ue_e2sm, 5, is_rollback_trigger ? 1 : 10,
                                       target_min_prb, target_ded_prb);
  std::string req_status = acked ? "ACKED" : "REJECTED";

  std::cout << std::endl
            << "[E2SM-RC " << (is_rollback_trigger ? "ROLLBACK" : "TRIGGER")
            << "] UE=" << ue_id << " | DL=" << dl_kbps
            << " kbps | Enviando RIC_CONTROL_REQUEST (Style 2, Action 6, Step="
            << next_step << ", MinPRB=" << target_min_prb
            << "%, DedPRB=" << target_ded_prb
            << "%) -> Protocolo=" << req_status << std::endl;

  std::ostringstream before_ss, pending_after_ss;
  before_ss << std::fixed << std::setprecision(2) << "{" << Q << "dl_kbps" << Q
            << ":" << dl_kbps << "," << Q << "ul_kbps" << Q << ":" << ul_kbps
            << "}";
  pending_after_ss << "{" << Q << "efficacy" << Q << ":" << Q << "PENDING" << Q
                   << "}";

  if (acked) {
    ctx.prb_step = next_step;

    enqueue_control_action_audit(action_id, correlation_id, ue_id,
                                 trigger_reason, action_type, payload_sent,
                                 req_status, "OBSERVING", before_ss.str(),
                                 pending_after_ss.str(), now_ms, std::nullopt);
    ctx.pending_verify = PendingVerification{
        action_id,   correlation_id, ue_id,      trigger_reason,
        action_type, payload_sent,   req_status, dl_kbps,
        ul_kbps,     now_ms,         cur_verify, is_rollback_trigger};
  } else {
    std::ostringstream fail_after_ss;
    fail_after_ss << "{" << Q << "efficacy" << Q << ":" << Q << "NOT_APPLIED"
                  << Q << "}";
    enqueue_control_action_audit(action_id, correlation_id, ue_id,
                                 trigger_reason, action_type, payload_sent,
                                 req_status, "FAILED", before_ss.str(),
                                 fail_after_ss.str(), now_ms, now_ms);
  }
}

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
        } else if (meas_name == "RRU.PrbTotDl") {
          snap.prb_dl_usage_pct = std::min(100.0, std::max(0.0, val));
        } else if (meas_name == "RRU.PrbUsedDl") {
          snap.prb_dl_used = val;
        } else if (meas_name == "DRB.RlcSduDelayDl") {
          snap.rlc_sdu_delay_dl_ms = val;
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
void process_ue_sample(UeKpmSnapshot &snap, const ue_id_e2sm_t *ue_e2sm,
                       int64_t arrival_ms, int64_t latency_us) {
  if (!snap.throughput_dl_kbps.has_value() &&
      !snap.throughput_ul_kbps.has_value()) {
    return;
  }
  uint64_t seq = g_event_seq.fetch_add(1, std::memory_order_relaxed);
  snap.source_node_id = g_cfg.source_node_id;
  snap.measurement_timestamp_ms = arrival_ms;
  snap.e2_latency_us = latency_us;
  {
    std::lock_guard<std::mutex> plock(g_policy_mtx);
    snap.sla_threshold_dl_kbps = g_cfg.sla_min_dl_kbps;
  }
  snap.event_id = snap.source_node_id + "-ue" + std::to_string(snap.ue_id) +
                  "-" + std::to_string(arrival_ms) + "-" + std::to_string(seq);
  compute_derived_and_diagnosis(snap);
  std::string event_id_copy = snap.event_id;
  double dl_val = snap.throughput_dl_kbps.value_or(0.0);
  double ul_val = snap.throughput_ul_kbps.value_or(0.0);
  g_http_queue.push(HttpOutboxItem{
      g_cfg.telemetry_url, "[xApp-KPM] UE=" + std::to_string(snap.ue_id),
      serialize_snapshot_v1(snap)});
  if (snap.throughput_dl_kbps.has_value()) {
    evaluate_rc_closed_loop(snap.ue_id, ue_e2sm, *snap.throughput_dl_kbps,
                            snap.throughput_ul_kbps.value_or(0.0),
                            snap.event_id, snap.measurement_timestamp_ms);
  }

  if (ue_e2sm != nullptr && g_cfg.simulate_extra_ues > 0) {
    for (uint32_t idx = 1; idx <= g_cfg.simulate_extra_ues; ++idx) {
      UeKpmSnapshot extra = snap;
      extra.ue_id = snap.ue_id + idx;
      extra.event_id = generate_uuid_v4();

      if (extra.throughput_dl_kbps.has_value()) {
        double factor = (idx % 2 == 1) ? 1.28 : 0.86;
        extra.throughput_dl_kbps = (*extra.throughput_dl_kbps) * factor;
      }
      if (extra.throughput_ul_kbps.has_value()) {
        extra.throughput_ul_kbps =
            (*extra.throughput_ul_kbps) * (idx % 2 == 1 ? 1.15 : 0.90);
      }
      if (extra.prb_dl_used.has_value()) {
        extra.prb_dl_used = (*extra.prb_dl_used) * (idx % 2 == 1 ? 0.75 : 1.15);
      }

      compute_derived_and_diagnosis(extra);
      std::string extra_json = serialize_snapshot_v1(extra);
      std::ostringstream extra_lbl;
      extra_lbl << std::fixed << std::setprecision(2)
                << "[E2SM-KPM] UE=" << extra.ue_id
                << " | DL=" << extra.throughput_dl_kbps.value_or(0.0)
                << " kbps | " << extra.diagnosis;
      g_http_queue.push(HttpOutboxItem{g_cfg.telemetry_url, extra_lbl.str(),
                                       std::move(extra_json)});

      if (extra.throughput_dl_kbps.has_value()) {
        evaluate_rc_closed_loop(extra.ue_id, ue_e2sm, *extra.throughput_dl_kbps,
                                extra.throughput_ul_kbps.value_or(0.0),
                                extra.event_id, extra.measurement_timestamp_ms);
      }
    }
  }
}
} // namespace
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
  int64_t raw_start =
      static_cast<int64_t>(ind->hdr.kpm_ric_ind_hdr_format_1.collectStartTime);
  bool valid_start =
      (raw_start > 1600000000LL); // Epoch em segundos (>= ano 2020)
  int64_t origin_ms = valid_start ? (raw_start * 1000LL) : arrival_ms;
  int64_t latency_us = 0;

  if (valid_start && now_us >= 0) {
    int64_t collect_start_us = raw_start * 1000000LL;
    if (now_us >= collect_start_us &&
        (now_us - collect_start_us) < 60000000LL) {
      latency_us = now_us - collect_start_us;
    }
  }
  if (ind->msg.type == FORMAT_1_INDICATION_MESSAGE) {
    UeKpmSnapshot cell_snap{};
    parse_kpm_format_1(&ind->msg.frm_1, cell_snap);
    if (cell_snap.prb_dl_used.has_value()) {
      g_cell_prb_dl_used.store(cell_snap.prb_dl_used.value(),
                               std::memory_order_relaxed);
    }
    if (cell_snap.prb_dl_available.has_value()) {
      g_cell_prb_dl_avail.store(cell_snap.prb_dl_available.value(),
                                std::memory_order_relaxed);
    }
    if (cell_snap.prb_dl_usage_pct.has_value()) {
      g_cell_prb_dl_pct.store(cell_snap.prb_dl_usage_pct.value(),
                              std::memory_order_relaxed);
    }
    if (cell_snap.throughput_dl_kbps.has_value() ||
        cell_snap.throughput_ul_kbps.has_value()) {
      process_ue_sample(cell_snap, nullptr, origin_ms, latency_us);
    }
  } else if (ind->msg.type == FORMAT_3_INDICATION_MESSAGE) {
    const kpm_ind_msg_format_3_t *msg = &ind->msg.frm_3;
    for (size_t i = 0; i < msg->ue_meas_report_lst_len; i++) {
      UeKpmSnapshot snap{};
      const ue_id_e2sm_t &ue = msg->meas_report_per_ue[i].ue_meas_report_lst;
      if (ue.type == GNB_UE_ID_E2SM) {
        snap.ue_id = ue.gnb.amf_ue_ngap_id;
      }
      parse_kpm_format_1(&msg->meas_report_per_ue[i].ind_msg_format_1, snap);
      const double dl = snap.throughput_dl_kbps.value_or(0.0);
      const double ul_kbps = snap.throughput_ul_kbps.value_or(0.0);
      std::cout << "[E2SM-KPM-UE] UE=" << snap.ue_id << " | DL=" << dl
                << " kbps | UL=" << ul_kbps << " kbps\n";
      process_ue_sample(snap, &ue, origin_ms, latency_us);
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
void fill_sst_matching_cond(kpm_act_def_format_4_t &frm) {
  frm.matching_cond_lst_len = 1;
  frm.matching_cond_lst = static_cast<matching_condition_format_4_lst_t *>(
      calloc(1, sizeof(matching_condition_format_4_lst_t)));
  auto &test_info = frm.matching_cond_lst[0].test_info_lst;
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
    fill_sst_matching_cond(kpm_sub.ad->frm_4);
    kpm_sub.ad->frm_4.action_def_format_1 = fill_act_def_frm_1(report_item);
  }
  return kpm_sub;
} // namespace
int main(int argc, char *argv[]) {
  curl_global_init(CURL_GLOBAL_ALL);
  g_http_queue.init(g_cfg.queue_max_size);
  g_worker_thread = std::thread(http_outbox_worker);
  g_a1_thread = std::thread(a1_policy_sync_worker);
  fr_args_t args = init_fr_args(argc, argv);
  init_xapp_api(&args);
  sleep(1);
  e2_node_arr_xapp_t nodes = e2_nodes_xapp_api();
  std::unique_ptr<e2_node_arr_xapp_t, decltype(&free_e2_node_arr_xapp)>
      nodes_guard(&nodes, free_e2_node_arr_xapp);
  if (nodes.len == 0) {
    std::cerr << "[Erro] Nenhum no E2 conectado ao Near-RT RIC.\n";
    g_a1_stop.store(true, std::memory_order_relaxed);
    if (g_a1_thread.joinable())
      g_a1_thread.join();
    g_http_queue.shutdown();
    if (g_worker_thread.joinable())
      g_worker_thread.join();
    curl_global_cleanup();
    return 1;
  }
  std::cout << "=== xApp Closed-Loop KPM + E2SM-RC v5.0.1 (5G SA Real + C++17) "
               "Iniciado ===\n";
  std::cout << "SLA DL: " << g_cfg.sla_min_dl_kbps
            << " kbps | Trigger: " << g_cfg.rc_trigger_samples
            << " amostras | Cooldown: " << g_cfg.rc_cooldown_ms << " ms\n";
  constexpr int KPM_RAN_FUNCTION_ID = 2;
  constexpr int RC_RAN_FUNCTION_ID = 3;
  for (size_t i = 0; i < nodes.len; ++i) {
    e2_node_connected_xapp_t *n = &nodes.n[i];
    const bool is_du = (n->id.type == ngran_gNB_DU);
    if (!g_active_node.valid && is_du) {
      g_active_node.valid = true;
      g_active_node.id = n->id;
    }
    std::string subscribed_styles;
    bool kpm_present = false;
    const int ran_type = static_cast<int>(n->id.type);
    for (size_t idx = 0; idx < n->len_rf; ++idx) {
      if (n->rf[idx].id == RC_RAN_FUNCTION_ID && is_du) {
        const auto &rc_def = n->rf[idx].defn.rc;
        if (rc_def.ctrl != nullptr && rc_def.ctrl->sz_seq_ctrl_style > 0) {
          for (size_t s = 0; s < rc_def.ctrl->sz_seq_ctrl_style; ++s) {
            if (rc_def.ctrl->seq_ctrl_style[s].style_type == 2) {
              g_active_node.valid = true;
              g_active_node.id = n->id;
              g_active_node.supports_rc_style_1 = true;
              std::cout << "[E2-DISC-RC] O-DU (ngran_gNB_DU) E2SM-RC Style 2 "
                           "(PRB Quota) "
                           "selecionado com sucesso!\n";
            }
          }
        }
      }
      if (n->rf[idx].id != KPM_RAN_FUNCTION_ID)
        continue;
      kpm_present = true;
      const auto &kpm_def = n->rf[idx].defn.kpm;
      if (kpm_def.sz_ric_report_style_list == 0) {
        std::cout << "[E2-METRICS] i=" << i << " ran_type=" << ran_type
                  << " style_list=0\n";
      }
      for (size_t j = 0; j < kpm_def.sz_ric_report_style_list; ++j) {
        const auto *report_item = &kpm_def.ric_report_style_list[j];
        auto style = report_item->report_style_type;
        bool has_thp_metric = false;
        std::string announced;
        for (size_t m = 0; m < report_item->meas_info_for_action_lst_len; ++m) {
          std::string mname(
              reinterpret_cast<const char *>(
                  report_item->meas_info_for_action_lst[m].name.buf),
              report_item->meas_info_for_action_lst[m].name.len);
          if (!announced.empty()) {
            announced += ",";
          }
          announced += mname;
          if (mname == "DRB.UEThpDl" || mname == "DRB.UEThpUl") {
            has_thp_metric = true;
          }
        }
        std::cout << "[E2-METRICS] i=" << i << " ran_type=" << ran_type
                  << " style=" << (style + 1)
                  << " metrics=" << (announced.empty() ? "none" : announced)
                  << "\n";
        if (style != STYLE_1_RIC_SERVICE_REPORT &&
            style != STYLE_4_RIC_SERVICE_REPORT) {
          continue;
        }
        if (!has_thp_metric) {
          continue;
        }
        kpm_sub_data_t kpm_sub = build_kpm_subscription(report_item);
        sm_ans_xapp_t ans = report_sm_xapp_api(&n->id, KPM_RAN_FUNCTION_ID,
                                               &kpm_sub, sm_cb_kpm);
        if (ans.success) {
          if (!subscribed_styles.empty()) {
            subscribed_styles += ",";
          }
          subscribed_styles += std::to_string(style + 1);
          std::cout << "[E2-SUB] Assinatura E2SM-KPM ativa (Report Style "
                    << (style + 1) << ")\n";
        }
        free_kpm_sub_data(&kpm_sub);
      }
    }
    if (!kpm_present) {
      std::cout << "[E2-METRICS] i=" << i << " ran_type=" << ran_type
                << " metrics=none\n";
    }
    std::cout << "[E2-NODE] i=" << i
              << " ran_type=" << static_cast<int>(n->id.type) << " styles="
              << (subscribed_styles.empty() ? "none" : subscribed_styles)
              << "\n";
  }
  xapp_wait_end_api();
  while (!try_stop_xapp_api()) {
    usleep(1000);
  }
  g_http_queue.shutdown();
  if (g_worker_thread.joinable()) {
    g_worker_thread.join();
  }
  curl_global_cleanup();
  return 0;
}
